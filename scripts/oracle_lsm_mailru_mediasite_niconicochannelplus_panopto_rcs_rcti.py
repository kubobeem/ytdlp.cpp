"""Oracle for batch3 part A: lsm + mailru + mediasite."""


def _part_a():
    """Oracle for batch3 part A (lsm.py + mailru.py +
    mediasite.py).

    Plain-Python replication of key transformations in
    batch3_draft_a.cpp / upstream lsm.py (LSMLREmbed,
    LSMLTVEmbed, LSMReplay), mailru.py (MailRu, MailRuMusic,
    MailRuMusicSearch + the unregistered
    MailRuMusicSearchBaseIE) and mediasite.py (Mediasite,
    MediasiteCatalog, MediasiteNamedCatalog), using the same
    canned fixtures as batch3_draft_a_test.cpp. No upstream
    import, no network.
    Usage: python3 batch3_draft_a_oracle.py
    Prints the expected values the C++ tests assert, and
    self-checks the registration-order claim: order IS
    load-bearing (MailRu swallows crafted music URLs and
    my.mail.ru Mediasite URLs), proven below by dispatching
    the overlap cases in reversed order and getting a
    different extractor. Also pins the two upstream crashes
    the port deliberately fixes (MailRu meta_url=None,
    Mediasite Presentation=None).
    """

    import json
    import re
    import urllib.parse

    def _drop_none(d):
        return {k: v for k, v in d.items() if v is not None}

    # ---- dispatch / registration order ----
    # Upstream _VALID_URL patterns verbatim (verbose form;
    # the C++ port flattens (?x)/(?xi) equivalently).
    _id_re = (r'(?:[0-9a-f]{32,34}|[0-9a-f]{8}-[0-9a-f]{4}-'
              r'[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12,14})')
    _patterns = {
        'LSMLREmbed': r'''(?x)
            https?://(?:
                (?:latvijasradio|lr1|lr2|klasika|lr4|naba|
                   radioteatris)\.lsm|
                pieci
            )\.lv/[^/?#]+/(?:pleijeris|embed)/?\?
            (?:[^#]+&)?(?:show|id)=(?P<id>\d+)''',
        'LSMLTVEmbed':
            r'https?://ltv\.lsm\.lv/embed\?(?:[^#]+&)?'
            r'c=(?P<id>[^#&]+)',
        'LSMReplay':
            r'https?://replay\.lsm\.lv/[^/?#]+/'
            r'(?:skaties/|klausies/)?(?:ieraksts|statja)/'
            r'[^/?#]+/(?P<id>\d+)',
        'MailRu': r'''(?x)
            https?://(?:(?:www|m|videoapi)\.)?my\.mail\.ru/+
            (?:
                video/.*\#video=/?(?P<idv1>(?:[^/]+/){3}\d+)|
                (?:videos/embed/)?(?:(?P<idv2prefix>
                    (?:[^/]+/+){2})(?:video/(?:embed/)?)?
                    (?P<idv2suffix>[^/]+/\d+))(?:\.html)?|
                (?:video/embed|\+/video/meta)/(?P<metaid>\d+)
            )''',
        'MailRuMusic':
            r'https?://my\.mail\.ru/+music/+songs/+[^/?#&]+-'
            r'(?P<id>[\da-f]+)',
        'MailRuMusicSearch':
            r'https?://my\.mail\.ru/+music/+search/+'
            r'(?P<id>[^/?#&]+)',
        'MediasiteCatalog':
            r'(?xi)(?P<url>https?://[^/]+/Mediasite)'
            r'/Catalog/Full/(?P<catalog_id>' + _id_re + r')'
            r'(?:/(?P<current_folder_id>' + _id_re + r')'
            r'/(?P<root_dynamic_folder_id>' + _id_re + r'))?',
        'Mediasite':
            r'(?xi)https?://[^/]+/Mediasite/'
            r'(?:Play|Showcase/[^/#?]+/Presentation)/'
            r'(?P<id>' + _id_re + r')(?P<query>\?[^#]+|)',
        'MediasiteNamedCatalog':
            r'(?xi)(?P<url>https?://[^/]+/Mediasite)'
            r'/Catalog/catalogs/(?P<catalog_name>[^/?#&]+)',
    }
    # Registration order used by
    # register_lsm_mailru_mediasite_extractors (global
    # _extractors.py order).
    registration_order = [
        'LSMLREmbed', 'LSMLTVEmbed', 'LSMReplay',
        'MailRu', 'MailRuMusic', 'MailRuMusicSearch',
        'MediasiteCatalog', 'Mediasite', 'MediasiteNamedCatalog',
    ]

    def dispatch(url, order):
        for key in order:
            m = re.match(_patterns[key], url)
            if m:
                return key, m.groupdict()
        return None, {}

    cases = [
        # _VALID_URL's id group captures the last show/id
        # value ('0' here); _real_extract ignores it and
        # re-derives the id from parse_qs (see below).
        ('https://lr1.lsm.lv/lv/embed/?id=183522&show=0',
         'LSMLREmbed', '0'),
        ('https://pieci.lv/lv/embed/?id=168896',
         'LSMLREmbed', '168896'),
        ('https://lr1.lsm.lv/lv/pleijeris/?embed=0&id=48205',
         'LSMLREmbed', '48205'),
        ('https://ltv.lsm.lv/embed?c=abc%3D%3D',
         'LSMLTVEmbed', 'abc%3D%3D'),
        ('https://replay.lsm.lv/ru/skaties/statja/ltv/355067/x',
         'LSMReplay', '355067'),
        ('http://m.my.mail.ru/mail/3sktvtr/video/_myvideo/'
         '138.html', 'MailRu', None),
        ('https://my.mail.ru/video/embed/7949340477499637815',
         'MailRu', None),
        ('https://videoapi.my.mail.ru/videos/embed/mail/'
         'cloud-strife/Games/2009.html', 'MailRu', None),
        ('https://my.mail.ru/music/songs/slug-'
         '4e31f7125d0dfaef505d947642366893',
         'MailRuMusic', '4e31f7125d0dfaef505d947642366893'),
        ('https://my.mail.ru/music/search/black%20shadow',
         'MailRuMusicSearch', 'black%20shadow'),
        ('https://media.example.com/Mediasite/Play/' + 'a' * 32,
         'Mediasite', 'a' * 32),
        ('https://media.example.com/mediasite/Play/'
         '2db6c271-681e-4f19-9af3-c60d1f82869b1d',
         'Mediasite', '2db6c271-681e-4f19-9af3-c60d1f82869b1d'),
        ('http://events.example.com/Mediasite/Catalog/Full/'
         + 'e' * 32, 'MediasiteCatalog', None),
        ('https://media.example.com/Mediasite/Catalog/catalogs/'
         'my-name', 'MediasiteNamedCatalog', None),
        ('https://example.com/video/123', None, None),
        ('https://lr1.lsm.lv/lv/embed/?id=', None, None),
        ('https://my.mail.ru/music/songs/slug', None, None),
        ('https://media.example.com/Mediasite/Play/short',
         None, None),
    ]
    for url, key, video_id in cases:
        got_key, groups = dispatch(url, registration_order)
        assert got_key == key, (url, got_key, key)
        assert groups.get('id') == video_id, (url, groups)
        # Non-overlap cases dispatch the same in reverse.
        rev_key, _ = dispatch(url, list(reversed(
            registration_order)))
        assert rev_key == key, (url, rev_key, key)
    print(f'dispatch: {len(cases)} cases, reversed agrees')

    # Load-bearing overlaps: MailRu first wins; reversed
    # order gives the music/mediasite extractor instead.
    overlaps = [
        ('https://my.mail.ru/music/search/foo/123',
         'MailRu', 'MailRuMusicSearch'),
        ('https://my.mail.ru/music/songs/foo-abc123/456',
         'MailRu', 'MailRuMusic'),
        ('https://my.mail.ru/Mediasite/Play/' + 'a' * 32
         + '/123', 'MailRu', 'Mediasite'),
    ]
    for url, key, rev_expected in overlaps:
        got_key, _ = dispatch(url, registration_order)
        assert got_key == key, (url, got_key, key)
        rev_key, _ = dispatch(url, list(reversed(
            registration_order)))
        assert rev_key == rev_expected, (url, rev_key)
    print(f'dispatch overlaps: {len(overlaps)} cases, '
          'order is load-bearing')

    # MailRu group extraction for the fixture URLs.
    _, g = dispatch(
        'http://my.mail.ru/video/top#video=/mail/'
        'sonypicturesrus/75/76', registration_order)
    assert g['idv1'] == 'mail/sonypicturesrus/75/76', g
    _, g = dispatch(
        'http://my.mail.ru/corp/hitech/video/'
        'news_hi-tech_mail_ru/1263.html', registration_order)
    assert g['idv2prefix'] + g['idv2suffix'] == \
        'corp/hitech/news_hi-tech_mail_ru/1263', g
    _, g = dispatch('https://my.mail.ru/video/embed/7949',
                    registration_order)
    assert g['metaid'] == '7949', g
    print('mailru groups: idv1/idv2/metaid as expected')

    # ---- lsm LR video_id selection ----
    def lr_video_id(url):
        query = urllib.parse.parse_qs(
            urllib.parse.urlparse(url).query)
        for key in ('show', 'id'):
            values = query.get(key)
            if not values:
                continue
            try:
                n = int(values[0])
            except ValueError:
                continue
            if n:
                return str(n)
        return None

    assert lr_video_id(
        'https://lr1.lsm.lv/lv/embed/?id=166557&show=0'
    ) == '166557'
    assert lr_video_id(
        'https://radioteatris.lsm.lv/lv/embed/?id=&show=1270'
    ) == '1270'
    assert lr_video_id(
        'https://latvijasradio.lsm.lv/lv/embed/?id=183522'
    ) == '183522'
    print('lsm lr video_id: show=0 falls through, show wins')

    # LR entries: audio then video, truthy id only, video
    # title fallback.
    media = {
        'audio': [{'id': 'a303104', 'title': 'Show'}],
        'video': [{'id': 'v303104'}, {'id': ''}, {'title': 'x'}],
    }
    items = [item for key in ('audio', 'video')
             for item in media.get(key, []) if item.get('id')]
    assert [i['id'] for i in items] == ['a303104', 'v303104']
    title = None
    if items[1]['id'].startswith('v') and not title:
        for audio in media['audio']:
            if audio['id'][1:] == items[1]['id'][1:] \
                    and audio.get('title'):
                title = f"{audio['title']} - Video Version"
    assert title == 'Show - Video Version'
    print(f'lsm lr entries: {[i["id"] for i in items]} '
          f'title={title!r}')

    # ---- lsm LTV embed dispatch ----
    def ltv(source):
        embed_type = str(source.get('name')) \
            if source.get('name') is not None else None
        if embed_type in ('backscreen', 'telia'):
            return 'CloudyCDN', source.get('embed_url')
        if embed_type == 'youtube':
            return 'Youtube', str(source.get('id'))
        raise ValueError(f'Unsupported embed type {embed_type!r}')

    assert ltv({'name': 'backscreen',
                'embed_url': 'https://cdn.example.com/embed/1'}
               ) == ('CloudyCDN',
                     'https://cdn.example.com/embed/1')
    assert ltv({'name': 'telia', 'embed_url': 'u'})[0] == \
        'CloudyCDN'
    assert ltv({'name': 'youtube', 'id': 'wUnFArIPDSY'}) == \
        ('Youtube', 'wUnFArIPDSY')
    try:
        ltv({'name': 'vimeo', 'id': '123'})
        raise AssertionError('vimeo should raise')
    except ValueError as e:
        assert str(e) == "Unsupported embed type 'vimeo'"
    print('lsm ltv: backscreen/telia/youtube/unsupported')

    # ---- lsm replay ----
    # _fix_nuxt_data
    def fix_nuxt(webpage):
        return re.sub(
            r'Object\.create\(null(?:,(\{.+\}))?\)',
            lambda m: m.group(1) or 'null', webpage)

    assert fix_nuxt('extra2:Object.create(null),'
                    'extra:Object.create(null,{foo:1})}') == \
        'extra2:null,extra:{foo:1}}'
    # description: lead '' present wins over body.
    media_item = {'lead': '', 'body': 'Body text'}
    description = next(
        (media_item[k] for k in ('lead', 'body')
         if media_item.get(k) is not None), None)
    assert description == ''
    # parse_iso8601 fixture value.
    import datetime
    ts = int(datetime.datetime(
        2023, 11, 21, tzinfo=datetime.timezone.utc).timestamp())
    assert ts == 1700524800, ts
    print(f'lsm replay: fix_nuxt ok, description={description!r} '
          f'timestamp={ts}')

    # ---- mailru video ----
    # Upstream crash pin: meta_url None -> re.match TypeError,
    # so the fallback is unreachable upstream; the port
    # treats None like '' and reaches it.
    try:
        re.match(r'\/\+\/', None)
        raise AssertionError('re.match(None) should raise')
    except TypeError:
        pass
    meta_url = '/+/video/meta/111'
    if re.match(r'\/\+\/', meta_url):
        meta_url = urllib.parse.urljoin(
            'https://my.mail.ru', meta_url)
    assert meta_url == 'https://my.mail.ru/+/video/meta/111'

    def remove_end(s, end):
        return s[:-len(end)] if end and s.endswith(end) else s

    assert remove_end('Movie.mp4', '.mp4') == 'Movie'
    assert remove_end('Second Regex.mp4.backup', '.mp4') == \
        'Second Regex.mp4.backup'

    videos = [
        {'url': 'https://cdn.example.com/mail/720.mp4',
         'key': '720p'},
        {'url': 'https://cdn.example.com/mail/hd.mp4',
         'key': 'HD'},
        {'url': '', 'key': '360p'},
        {'key': '240p'},
    ]
    formats = []
    for f in videos:
        if not f.get('url'):
            continue
        m = re.match(r'^(\d+)[pP]$', f['key']) \
            if f.get('key') else None
        formats.append(_drop_none({
            'url': f['url'], 'format_id': f.get('key'),
            'height': int(m.group(1)) if m else None}))
    assert formats == [
        {'url': 'https://cdn.example.com/mail/720.mp4',
         'format_id': '720p', 'height': 720},
        {'url': 'https://cdn.example.com/mail/hd.mp4',
         'format_id': 'HD'}], formats
    acc_id, item_id = 46301138, 76
    assert f'{acc_id}_{item_id}' == '46301138_76'
    print(f'mailru formats: {formats}')

    # Page-config regexes (both alternatives).
    page = ('<script class="sp-video__page-config">'
            '{"metaUrl":"/+/video/meta/111"}</script>')
    m = re.search(
        r'(?s)<script[^>]+class="sp-video__page-config"[^>]*>'
        r'(.+?)</script>', page)
    assert json.loads(m.group(1))['metaUrl'] == \
        '/+/video/meta/111'
    page2 = ('{"video": {"metaUrl": '
             '"https://my.mail.ru/+/video/meta/333"},'
             '"other":1}')
    m = re.search(r'(?s)"video":\s*({.+?}),', page2)
    assert json.loads(m.group(1))['metaUrl'].endswith('/333')
    print('mailru page config: both regex alternatives')

    # ---- mailru music track ----
    def parse_duration(s):
        if not isinstance(s, str) or not s.strip():
            return None
        parts = s.strip().split(':')
        try:
            nums = [float(p) for p in parts]
        except ValueError:
            return None
        total = 0
        for n in nums:
            total = total * 60 + n
        return total

    assert parse_duration('4:40') == 280
    assert parse_duration('1:02') == 62

    def extract_track(t, fatal=True):
        audio_url = t['URL'] if fatal else t.get('URL')
        if not audio_url:
            return None
        audio_id = t['File'] if fatal else t.get('File')
        if not audio_id:
            return None
        track = t.get('Name') or t.get('Name_Text_HTML')
        artist = t.get('Author') or t.get('Author_Text_HTML')
        if track:
            title = f'{artist} - {track}' if artist else track
        else:
            title = audio_id
        return _drop_none({
            'extractor_key': 'MailRuMusic', 'id': audio_id,
            'title': title,
            'thumbnail': t.get('AlbumCoverURL')
            or t.get('FiledAlbumCover'),
            'uploader': t.get('OwnerName')
            or t.get('OwnerName_Text_HTML'),
            'uploader_id': t.get('UploaderID'),
            'duration': t.get('DurationInSeconds')
            or parse_duration(t.get('Duration')
                              or t.get('DurationStr')),
            'view_count': t.get('PlayCount')
            or t.get('PlayCount_hr'),
            'vcodec': 'none',
            'abr': int(t['BitRate']) if t.get('BitRate')
            else None,
            'track': track, 'artist': artist,
            'album': t.get('Album'), 'url': audio_url})

    track = extract_track({
        'File': 'song1', 'URL': 'https://cdn.example.com/s.mp3',
        'FiledAlbumCover': 'https://img.example.com/filed.jpg',
        'OwnerName_Text_HTML': 'Owner', 'Duration': '4:40',
        'PlayCount_hr': '42', 'Name': 'Shadow',
        'Author': 'Black', 'BitRate': '192'})
    assert track['title'] == 'Black - Shadow'
    assert track['duration'] == 280
    assert track['thumbnail'].endswith('filed.jpg')
    assert extract_track({'File': 'bad1'}, fatal=False) is None
    bare = extract_track(
        {'File': 'song2',
         'URL': 'https://cdn.example.com/song2.mp3'},
        fatal=False)
    assert bare['title'] == 'song2' and 'track' not in bare
    print(f'mailru track: {track["title"]!r} '
          f'duration={track["duration"]}')

    # Search request query shape.
    search_params = json.dumps(
        {'music': {'limit': 100, 'offset': 0}})
    assert search_params == \
        '{"music": {"limit": 100, "offset": 0}}'
    print(f'mailru search_params: {search_params}')

    # Search pagination quirk: total=100 fetches 0/100/200.
    pages = {
        0: {'MusicData': [{'File': 'bad1'},
                          {'File': 'song1',
                           'URL': 'https://cdn.example.com/1'}],
            'Results': {'music': {'Total': 100}}},
        100: {'MusicData': [{'File': 'song2',
                             'URL': 'https://cdn.example.com/2'}],
              'Results': {'music': {'Total': 100}}},
        200: {'MusicData': [{'File': 'song3',
                             'URL': 'https://cdn.example.com/3'}],
              'Results': {'music': {'Total': 100}}},
    }
    entries, offsets, offset = [], [], 0
    while True:
        offsets.append(offset)
        search = pages[offset]
        music_data = search.get('MusicData')
        if not music_data or not isinstance(music_data, list):
            break
        for t in music_data:
            got = extract_track(t, fatal=False)
            if got:
                entries.append(got)
        total = search['Results']['music']['Total']
        if offset > total:
            break
        offset += 100
    assert offsets == [0, 100, 200], offsets
    assert [e['id'] for e in entries] == \
        ['song1', 'song2', 'song3']
    print(f'mailru search pagination: offsets={offsets} '
          f'entries={len(entries)}')

    # ---- mediasite ----
    # Upstream crash pin: title = presentation['Title'] runs
    # before the None check.
    presentation = None
    try:
        _ = presentation['Title']
        raise AssertionError('None subscript should raise')
    except TypeError:
        pass
    print('mediasite: upstream Presentation=None crash pinned')

    # Stream type names + secondary quality/thumbnail pref.
    stream_types = {0: 'video1', 2: 'slide', 3: 'presentation',
                    4: 'video2', 5: 'video3'}
    assert stream_types.get(0) == 'video1'
    assert stream_types.get(9, 'type%u' % 9) == 'type9'
    duration = 7713088 / 1000
    timestamp = 1413309600000 / 1000
    assert duration == 7713.088 and timestamp == 1413309600
    print(f'mediasite duration={duration} '
          f'timestamp={timestamp}')

    # Slides fragments (main fixture).
    def slide_fragments(stream, duration_ms, images):
        fname_template = re.sub(
            r'\{0:D([0-9]+)\}', r'{0:0\1}',
            stream['SlideImageFileNameTemplate'])
        fragments = []
        for i, slide in enumerate(stream['Slides']):
            if i == 0 and slide['Time'] > 0:
                default_slide = images.get('DefaultSlide')
                if default_slide is None:
                    default_slide = images.get(
                        'DefaultStreamImage')
                if default_slide is not None:
                    default_slide = default_slide['ImageFilename']
                if default_slide is not None:
                    fragments.append({
                        'path': default_slide,
                        'duration': slide['Time'] / 1000})
            try:
                next_time = stream['Slides'][i + 1]['Time']
                if not isinstance(next_time, (int, float)):
                    raise TypeError
            except (IndexError, TypeError):
                next_time = duration_ms \
                    if isinstance(duration_ms, (int, float)) \
                    else slide['Time']
            fragments.append({
                'path': fname_template.format(
                    slide.get('Number', i + 1)),
                'duration': (next_time - slide['Time']) / 1000})
        return fragments

    fragments = slide_fragments(
        {'SlideImageFileNameTemplate': 'slide_{0:D4}.jpg',
         'Slides': [{'Number': 1, 'Time': 5000},
                    {'Number': 2, 'Time': 65000},
                    {'Time': 125000}]},
        7713088, {'DefaultSlide': {'ImageFilename':
                                   'default.jpg'}})
    assert fragments == [
        {'path': 'default.jpg', 'duration': 5.0},
        {'path': 'slide_0001.jpg', 'duration': 60.0},
        {'path': 'slide_0002.jpg', 'duration': 60.0},
        {'path': 'slide_0003.jpg', 'duration': 7588.088},
    ], fragments
    fragments2 = slide_fragments(
        {'SlideImageFileNameTemplate': 's-{0}.jpg',
         'Slides': [{'Time': 2000}, {'Number': 10,
                                     'Time': 3000}]},
        5000, {'DefaultStreamImage':
               {'ImageFilename': 'stream-default.jpg'}})
    assert [f['path'] for f in fragments2] == \
        ['stream-default.jpg', 's-1.jpg', 's-10.jpg']
    assert [f['duration'] for f in fragments2] == [2.0, 1.0, 2.0]
    print(f'mediasite slides: {fragments}')

    # Anti-forgery tempered-greedy original vs the C++
    # alternation rewrite.
    upstream_token = (
        r'AntiForgeryToken\s*:\s*(["\'])'
        r'(?P<value>(?:(?!\1).)+)\1')
    rewritten_token = (
        r'AntiForgeryToken\s*:\s*(?:"([^"\n]+)"'
        r'|\'([^\'\n]+)\')')
    for page, expected in [
            ("AntiForgeryToken: 'placeholder-token', x",
             'placeholder-token'),
            ('AntiForgeryToken:"a\'b"', "a'b"),
            ("AntiForgeryToken: 'a\"b'", 'a"b'),
            ('no token here', None)]:
        m = re.search(upstream_token, page)
        got_up = m.group('value') if m else None
        m = re.search(rewritten_token, page)
        got_rw = next((g for g in m.groups() if g), None) \
            if m else None
        assert got_up == expected == got_rw, \
            (page, got_up, got_rw)
    print('mediasite anti-forgery rewrite: equivalent')

    # Catalog entries + title.
    catalog = {
        'PresentationDetailsList': [
            {'Id': 'a' * 32}, {'Id': 12345}, 'junk',
            {'Id': ''}, {}],
        'CurrentFolder': {'Name': 'Catalog Title'},
    }
    entries = []
    for video in catalog['PresentationDetailsList']:
        if not isinstance(video, dict):
            continue
        video_id = str(video['Id']) \
            if video.get('Id') is not None else None
        if not video_id:
            continue
        entries.append({
            '_type': 'url',
            'url': 'https://media.example.com/Mediasite/Play/'
            + video_id,
            'ie_key': 'Mediasite', 'id': video_id})
    assert [e['id'] for e in entries] == ['a' * 32, '12345']
    assert catalog['CurrentFolder']['Name'] == 'Catalog Title'
    print(f'mediasite catalog entries: '
          f'{[e["id"] for e in entries]}')

    # Named catalog id search.
    m = re.search(
        r'CatalogId\s*:\s*["\'](' + _id_re + r')',
        "CatalogId: '" + '3' * 32 + "'")
    assert m.group(1) == '3' * 32
    print('mediasite named catalog: id search ok')

    print('oracle batch3_draft_a: all assertions passed')



"""Oracle for batch3 part B: niconicochannelplus + panopto.

Plain-Python replication of key transformations in
batch3_draft_b.cpp / upstream niconicochannelplus.py
(NiconicoChannelPlus, NiconicoChannelPlusChannelVideos,
NiconicoChannelPlusChannelLives + the two unregistered bases) and
panopto.py (Panopto, PanoptoPlaylist, PanoptoList +
PanoptoBaseIE), using the same canned fixtures as
batch3_draft_b_test.cpp. No upstream import, no network.
Usage: python3 batch3_draft_b_oracle.py

Registration-order claim: the three nicochannel.jp patterns and
PanoptoList are disjoint from everything else, so their relative
order does not matter; PanoptoPlaylist MUST precede Panopto
(upstream PanoptoIE.suitable() excludes playlist URLs, and a
Viewer URL with both pid= and id= matches both patterns). Proven
below by dispatching in registration order, in an order with the
disjoint classes shuffled, and in fully reversed order (where
exactly the pid+id case flips to Panopto).
"""


def _part_b():
    import datetime as dt
    import json
    import re
    import urllib.parse

    # ---- dispatch / registration order ----
    # Upstream _VALID_URL patterns verbatim (Panopto ones expand
    # PanoptoBaseIE.BASE_URL_RE).
    _base = r'(?P<base_url>https?://[\w.-]+\.panopto.(?:com|eu)/Panopto)'
    _patterns = {
        'NiconicoChannelPlus':
            r'https?://nicochannel\.jp/(?P<channel>[\w.-]+)'
            r'/(?:video|live)/(?P<code>sm\w+)',
        'NiconicoChannelPlusChannelVideos':
            r'https?://nicochannel\.jp/(?P<id>[a-z\d\._-]+)'
            r'/videos(?:\?.*)?',
        'NiconicoChannelPlusChannelLives':
            r'https?://nicochannel\.jp/(?P<id>[a-z\d\._-]+)/lives',
        'Panopto':
            _base + r'/Pages/(Viewer|Embed)\.aspx.*(?:\?|&)id='
            r'(?P<id>[a-f0-9-]+)',
        'PanoptoPlaylist':
            _base + r'/Pages/(Viewer|Embed)\.aspx.*(?:\?|&)pid='
            r'(?P<id>[a-f0-9-]+)',
        'PanoptoList':
            _base + r'/Pages/Sessions/List\.aspx',
    }
    # Registration order used by
    # register_niconicochannelplus_panopto_extractors:
    # _extractors.py order within niconicochannelplus, then
    # PanoptoPlaylist before Panopto (suitable() emulation),
    # PanoptoList last.
    registration_order = [
        'NiconicoChannelPlusChannelLives',
        'NiconicoChannelPlusChannelVideos',
        'NiconicoChannelPlus',
        'PanoptoPlaylist',
        'Panopto',
        'PanoptoList',
    ]

    def dispatch(url, order):
        for key in order:
            m = re.match(_patterns[key], url)
            if m:
                return key, m.groupdict()
        return None, {}

    _pid = 'f3b39fcf-882f-4849-93d6-a9f401236d36'
    _vid = '26b3ae9e-4a48-4dcc-96ba-0befba08a0fb'
    cases = [
        ('https://nicochannel.jp/kaorin/video/smsDd8EdFLcVZk9yyAhD6H7H',
         'NiconicoChannelPlus', None),
        ('https://nicochannel.jp/testman/live/smDXbcrtyPNxLx9jc4BW69Ve',
         'NiconicoChannelPlus', None),
        # Uppercase channel: main pattern allows it...
        ('https://nicochannel.jp/Kaorin/video/smABC123',
         'NiconicoChannelPlus', None),
        ('https://nicochannel.jp/testman/videos',
         'NiconicoChannelPlusChannelVideos', 'testman'),
        ('https://nicochannel.jp/testman/videos?tag=x&vodType=1',
         'NiconicoChannelPlusChannelVideos', 'testman'),
        ('https://nicochannel.jp/testman/lives',
         'NiconicoChannelPlusChannelLives', 'testman'),
        # ...but the channel-list patterns are lowercase-only.
        ('https://nicochannel.jp/TestMan/videos', None, None),
        ('https://nicochannel.jp/TestMan/lives', None, None),
        # Channel literally named like a list segment.
        ('https://nicochannel.jp/videos/video/smABC123',
         'NiconicoChannelPlus', None),
        ('https://nicochannel.jp/videos/videos',
         'NiconicoChannelPlusChannelVideos', 'videos'),
        ('https://demo.hosted.panopto.com/Panopto/Pages/Viewer.aspx'
         f'?id={_vid}', 'Panopto', _vid),
        ('https://ucc.cloud.panopto.eu/Panopto/Pages/Embed.aspx'
         f'?id={_vid}', 'Panopto', _vid),
        (f'https://demo.hosted.panopto.com/Panopto/Pages/Viewer.aspx'
         f'?pid={_pid}', 'PanoptoPlaylist', _pid),
        # Both pid and id: playlist wins (suitable() exclusion).
        (f'https://howtovideos.hosted.panopto.com/Panopto/Pages/'
         f'Viewer.aspx?pid={_pid}&id={_vid}&advance=true',
         'PanoptoPlaylist', _pid),
        (f'https://howtovideos.hosted.panopto.com/Panopto/Pages/'
         f'Viewer.aspx?id={_vid}&pid={_pid}',
         'PanoptoPlaylist', _pid),
        ('https://demo.hosted.panopto.com/Panopto/Pages/Sessions/'
         'List.aspx#folderID=%22e4c6a2fc-1214-4ca0-8fb7-'
         'aef2e29ff63a%22', 'PanoptoList', None),
        # Upstream quirk: unescaped '.' in panopto.(com|eu).
        (f'https://demo.hosted.panoptoXcom/Panopto/Pages/Viewer.aspx'
         f'?id={_vid}', 'Panopto', _vid),
        # No subdomain: [\w.-]+\. requires one.
        (f'https://panopto.com/Panopto/Pages/Viewer.aspx?id={_vid}',
         None, None),
        # niconico.py territory, not this file.
        ('https://www.nicovideo.jp/watch/sm12345678', None, None),
        ('https://nicochannel.jp/kaorin/video/xx123', None, None),
        ('https://example.com/video/123', None, None),
    ]
    # Disjoint classes shuffled (playlist still before panopto).
    shuffled = [
        'PanoptoList', 'NiconicoChannelPlus', 'PanoptoPlaylist',
        'NiconicoChannelPlusChannelVideos', 'Panopto',
        'NiconicoChannelPlusChannelLives',
    ]
    for url, key, video_id in cases:
        got_key, groups = dispatch(url, registration_order)
        assert got_key == key, (url, got_key, key)
        assert groups.get('id') == video_id, (url, groups)
        assert dispatch(url, shuffled)[0] == key, url
    # Fully reversed: only the pid+id cases flip (to Panopto,
    # capturing the id= value), proving that pair is the only
    # load-bearing ordering.
    flipped = []
    for url, key, _ in cases:
        rev_key, rev_groups = dispatch(
            url, list(reversed(registration_order)))
        if rev_key != key:
            flipped.append((url, rev_key, rev_groups.get('id')))
    assert len(flipped) == 2, flipped
    assert all(k == 'Panopto' and i == _vid for _, k, i in flipped)
    # Main niconico groups: channel/code, no id group.
    _, groups = dispatch(cases[0][0], registration_order)
    assert groups == {'channel': 'kaorin',
                      'code': 'smsDd8EdFLcVZk9yyAhD6H7H'}, groups
    print(f'dispatch: {len(cases)} cases; only pid+id is '
          'order-sensitive (PanoptoPlaylist before Panopto)')

    # ---- niconicochannelplus ----
    # _find_fanclub_site_id: first domain match wins.
    providers = [
        {'domain': 'https://nicochannel.jp/other', 'id': 1},
        {'domain': 'https://nicochannel.jp/kaorin', 'id': 74},
        {'id': 99},
    ]
    fanclub_id = next(
        (p.get('id') for p in providers
         if p.get('domain') == 'https://nicochannel.jp/kaorin'),
        None)
    assert fanclub_id == 74
    # _get_channel_user_info body: json.dumps('null').
    assert json.dumps('null') == '"null"'

    # Live-status table (_get_live_status_and_session_id).
    def live_status(data):
        video_type = data.get('type')
        finished = data.get('live_finished_at')
        if video_type == 'vod':
            return 'was_live' if finished else 'not_live', {}
        if video_type == 'live':
            if not data.get('live_started_at'):
                return 'is_upcoming', None  # no session call
            if not finished:
                return 'is_live', {}
            payload = {'broadcast_type': 'dvr'}
            video = data.get('video') or {}
            if not (video.get('allow_dvr_flg')
                    and video.get('convert_to_vod_flg')):
                return 'error:ended-no-dvr', payload
            return 'was_live', payload
        return f'error:Unknown type: {video_type}', None

    assert live_status({'type': 'vod'}) == ('not_live', {})
    assert live_status({'type': 'vod',
                        'live_finished_at': '2022-01-01'})[0] \
        == 'was_live'
    assert live_status({'type': 'live'}) == ('is_upcoming', None)
    assert live_status({'type': 'live',
                        'live_started_at': 'x'}) == ('is_live', {})
    assert live_status({
        'type': 'live', 'live_started_at': 'x',
        'live_finished_at': 'y',
        'video': {'allow_dvr_flg': True,
                  'convert_to_vod_flg': True},
    }) == ('was_live', {'broadcast_type': 'dvr'})
    assert live_status({
        'type': 'live', 'live_started_at': 'x',
        'live_finished_at': 'y',
        'video': {'allow_dvr_flg': True,
                  'convert_to_vod_flg': False},
    })[0] == 'error:ended-no-dvr'
    assert live_status({'type': 'movie'})[0] \
        == 'error:Unknown type: movie'
    assert live_status({})[0] == 'error:Unknown type: None'

    # authenticated_url.format(session_id=...)
    auth = 'https://cdn.example.com/nico/master.m3u8?session={session_id}'
    assert auth.format(session_id='sess123') == \
        'https://cdn.example.com/nico/master.m3u8?session=sess123'

    # released_at -> timestamp fixture (2022-01-05T09:31:16+09:00).
    released = dt.datetime(2022, 1, 5, 9, 31, 16,
                           tzinfo=dt.timezone(dt.timedelta(hours=9)))
    assert int(released.timestamp()) == 1641342676, released
    print(f'niconico released_at timestamp: '
          f'{int(released.timestamp())}')

    # traverse dict subset: {str} filter, tags ellipsis.
    def str_or_none(v):
        return None if v is None else str(v)

    video_tags = [{'tag': 'alpha'}, {'tag': 1}, {'other': 'x'},
                  {'tag': 'beta'}]
    tags = [t['tag'] for t in video_tags
            if isinstance(t.get('tag'), str)]
    assert tags == ['alpha', 'beta']
    assert [t['tag'] for t in [] if isinstance(t.get('tag'), str)] \
        == []

    # Comments transform (incl. author_is_uploader always set:
    # the {lambda} runs on None upstream and yields False).
    def comment_out(c):
        out = {}
        if isinstance(c.get('nickname'), str):
            out['author'] = c['nickname']
        if str_or_none(c.get('sender_id')) is not None:
            out['author_id'] = str_or_none(c['sender_id'])
        if str_or_none(c.get('id')) is not None:
            out['id'] = str_or_none(c['id'])
        if isinstance(c.get('message'), str):
            out['text'] = c['message']
        out['author_is_uploader'] = c.get('sender_id') == '-1'
        return out

    assert comment_out({'nickname': 'owner', 'sender_id': '-1',
                        'id': 7, 'message': 'hi'}) == {
        'author': 'owner', 'author_id': '-1', 'id': '7',
        'text': 'hi', 'author_is_uploader': True}
    assert comment_out({'nickname': 'fan', 'sender_id': 42,
                        'message': 'yo'}) == {
        'author': 'fan', 'author_id': '42', 'text': 'yo',
        'author_is_uploader': False}
    assert comment_out({}) == {'author_is_uploader': False}
    # max_comments: int_or_none(arg) or 120.
    for arg, limit in [('', 120), ('5', 5), ('0', 120),
                       ('bogus', 120)]:
        try:
            n = int(arg)
        except ValueError:
            n = None
        assert (n or 120) == limit

    # Channel list query construction (videos) + pagination stop
    # rule (page yields < 12 entries -> last page).
    qs = urllib.parse.parse_qs(
        urllib.parse.urlparse(
            'https://nicochannel.jp/kaorin/videos'
            '?tag=alpha&vodType=1').query)
    query = {'tag': qs['tag'][0], 'sort': '-released_at',
             'vod_type': qs['vodType'][0]}
    assert query == {'tag': 'alpha', 'sort': '-released_at',
                     'vod_type': '1'}
    page_sizes = [12, 2]
    total, pages = 0, 0
    for size in page_sizes:
        pages += 1
        total += size
        if size < 12:
            break
    assert (total, pages) == (14, 2)
    # Playlist title f-string with a failed name lookup.
    assert f'{None}-lives' == 'None-lives'
    print('niconico: fanclub lookup, live-status table, tags, '
          'comments, pagination OK')

    # ---- panopto ----
    # _call_api error handling.
    def call_api_outcome(response, fatal=True):
        if not response:
            return 'none'
        error_code = response.get('ErrorCode')
        if error_code == 2:
            return 'login-required'
        if error_code is not None:
            msg = f'Panopto said: {response.get("ErrorMessage")}'
            return f'raise:{msg}' if fatal else f'warn:{msg}'
        return 'ok'

    assert call_api_outcome(None) == 'none'
    assert call_api_outcome({}) == 'none'
    assert call_api_outcome({'ErrorCode': 2}) == 'login-required'
    assert call_api_outcome({'ErrorCode': 5,
                             'ErrorMessage': 'boom'}) \
        == 'raise:Panopto said: boom'
    assert call_api_outcome({'ErrorCode': 5,
                             'ErrorMessage': 'boom'}, fatal=False) \
        == 'warn:Panopto said: boom'
    assert call_api_outcome({'ErrorCode': None,
                             'Delivery': {}}) == 'ok'
    assert call_api_outcome({'Delivery': {}}) == 'ok'

    # SessionStartTime -> timestamp.
    session_start = 13099184200
    assert session_start - 11640000000 == 1459184200

    # Chapters: int_or_none truncation, caption required.
    def chapters(timestamps):
        out = []
        for ts in timestamps or []:
            caption = ts.get('Caption')
            start, duration = ts.get('Time'), ts.get('Duration')
            start = int(start) if start is not None else None
            duration = int(duration) if duration is not None else None
            if not caption or start is None or duration is None:
                continue
            out.append({'start_time': start,
                        'end_time': start + duration,
                        'title': caption})
        return out

    fixture_timestamps = [
        {'Caption': 'Intro', 'Time': 0, 'Duration': 10,
         'EventTargetType': 'PowerPoint',
         'ObjectIdentifier': 'slide1', 'ObjectSequenceNumber': 1,
         'ObjectPublicIdentifier': 'pid1', 'SessionID': 'sess1',
         'AbsoluteTime': 123},
        {'Caption': '', 'Time': 10, 'Duration': 5},
        {'Caption': 'Next', 'Time': 10.9, 'Duration': 5.5},
        {'Caption': 'NoTime'},
    ]
    assert chapters(fixture_timestamps) == [
        {'start_time': 0, 'end_time': 10, 'title': 'Intro'},
        {'start_time': 10, 'end_time': 15, 'title': 'Next'},
    ]

    # mhtml fragments from the same timestamps.
    base = 'https://demo.hosted.panopto.com/Panopto'
    slides, chapter_frags = [], []
    for ts in fixture_timestamps:
        if (ts.get('EventTargetType') == 'PowerPoint'
                and ts.get('ObjectIdentifier') is not None
                and ts.get('ObjectSequenceNumber') is not None):
            slides.append({
                'url': base + '/Pages/Viewer/Image.aspx?id='
                f"{ts['ObjectIdentifier']}"
                f"&number={ts['ObjectSequenceNumber']}",
                'duration': ts.get('Duration')})
        if None not in (ts.get('ObjectPublicIdentifier'),
                        ts.get('SessionID'), ts.get('AbsoluteTime')):
            chapter_frags.append({
                'url': base + '/Pages/Viewer/Thumb.aspx'
                f"?eventTargetPID={ts['ObjectPublicIdentifier']}"
                f"&sessionPID={ts['SessionID']}"
                f"&number={ts.get('ObjectSequenceNumber')}"
                '&isPrimary=false'
                f"&absoluteTime={ts['AbsoluteTime']}",
                'duration': ts.get('Duration')})
    assert slides == [{'url': base + '/Pages/Viewer/Image.aspx'
                        '?id=slide1&number=1', 'duration': 10}]
    assert chapter_frags == [{
        'url': base + '/Pages/Viewer/Thumb.aspx?eventTargetPID=pid1'
        '&sessionPID=sess1&number=1&isPrimary=false&absoluteTime=123',
        'duration': 10}]

    # Stream format update: {'format_note': Tag, **fmt_kwargs}.
    fmt = {'url': 'https://cdn.example.com/pano/podcast.mp4',
           'ext': 'mp4'}
    fmt.update({'format_note': 'PODTAG', 'format_note': 'PODCAST'})
    # (dict literal above collapses; build it the upstream way:)
    fmt = {'url': 'https://cdn.example.com/pano/podcast.mp4',
           'ext': 'mp4'}
    update = {'format_note': 'PODTAG'}
    update.update({'format_note': 'PODCAST'})
    fmt.update(update)
    assert fmt['format_note'] == 'PODCAST'
    # Stream URL dedup: set of {StreamHttpUrl, StreamUrl} after
    # url_or_none filtering.
    def url_or_none(u):
        if not u or not isinstance(u, str):
            return None
        u = u.strip()
        return u if re.match(r'(?:(?:https?|ftps?):)?//', u) else None

    stream = {'StreamHttpUrl': 'https://cdn.example.com/pano/a.mp4',
              'StreamUrl': 'https://cdn.example.com/pano/a.mp4'}
    assert {url_or_none(stream[k])
            for k in ('StreamHttpUrl', 'StreamUrl')} \
        == {'https://cdn.example.com/pano/a.mp4'}
    assert url_or_none('notaurl') is None
    assert url_or_none(None) is None

    # cast/tags/channel traverse subsets.
    contributors = [{'DisplayName': 'Alice'}, {'DisplayName': ''},
                    {}, {'DisplayName': 'Bob'}]
    cast = [c.get('DisplayName') or None for c in contributors]
    cast = [c for c in cast if c is not None]
    assert cast == ['Alice', 'Bob']
    delivery_tags = [{'Content': 'Viewer'}, {},
                     {'Content': 'Enterprise'}]
    assert [t['Content'] for t in delivery_tags
            if t.get('Content') is not None] \
        == ['Viewer', 'Enterprise']
    # Long name '' is a valid traverse result and wins over short.
    def first_non_none(*values):
        for v in values:
            if v is not None:
                return v
        return None

    assert first_non_none('', 'Product') == ''
    assert first_non_none(None, 'Product') == 'Product'

    # _json2srt + subtitle language mapping.
    def srt_timecode(seconds):
        ms = round(seconds * 1000)
        h, ms = divmod(ms, 3600000)
        m, ms = divmod(ms, 60000)
        s, ms = divmod(ms, 1000)
        return f'{h:02d}:{m:02d}:{s:02d},{ms:03d}'

    def json2srt(data, delivery_duration):
        lines = []
        for i, line in enumerate(data):
            start = line['Time']
            if line.get('Duration'):
                end = start + line['Duration']
            else:
                end = (data[i + 1]['Time'] if i + 1 < len(data)
                       else delivery_duration)
            lines.append(f'{i + 1}\n{srt_timecode(start)} --> '
                         f'{srt_timecode(end)}\n{line["Caption"]}')
        return '\n\n'.join(lines)

    srt = json2srt(
        [{'Time': 0, 'Duration': 1.5, 'Caption': 'Hello'},
         {'Time': 1.5, 'Caption': 'World'}], 88.171)
    assert srt == ('1\n00:00:00,000 --> 00:00:01,500\nHello\n\n'
                   '2\n00:00:01,500 --> 00:01:28,171\nWorld'), srt
    lang_mapping = {0: 'en-US', 1: 'en-GB', 11: 'ja-JP'}
    assert lang_mapping.get(0) == 'en-US'
    assert (lang_mapping.get(99) or 'default') == 'default'
    print(f'panopto srt: {srt!r}')

    # get_first quirks (prepends '...': searches one level down).
    def get_first(obj, key, default=None):
        # traverse_obj(obj, (..., key), get_all=False) subset for
        # dict/list-of-dict shapes.
        values = obj.values() if isinstance(obj, dict) else obj
        for v in values or []:
            if isinstance(v, dict) and v.get(key) is not None:
                return v[key]
        return default

    # parse_qs values are lists: 'id' is never found, so the
    # PanoptoPlaylist --no-playlist branch is dead upstream.
    qs = urllib.parse.parse_qs(
        urllib.parse.urlparse(
            f'https://x/Panopto/Pages/Viewer.aspx?pid={_pid}'
            f'&id={_vid}').query)
    assert get_first(qs, 'id') is None
    # PanoptoList responses: only the {'d': {...}} shape works.
    assert get_first({'d': {'Results': [1, 2]}}, 'Results',
                     default=[]) == [1, 2]
    assert get_first({'Results': [1, 2]}, 'Results', default=[]) == []
    assert get_first(None, 'Results', default=[]) == []
    assert get_first({'d': {'Name': 'Showcase Videos'}}, 'Name') \
        == 'Showcase Videos'

    # _parse_fragment: JSON values in the fragment.
    def parse_fragment(url):
        fragment = urllib.parse.urlparse(url).fragment
        return {k: json.loads(v[0]) for k, v in
                urllib.parse.parse_qs(fragment).items()}

    frag = parse_fragment(
        'https://demo.hosted.panopto.com/Panopto/Pages/Sessions/'
        'List.aspx#folderID=%22e4c6a2fc-1214-4ca0-8fb7-'
        'aef2e29ff63a%22&view=2')
    assert frag == {'folderID': 'e4c6a2fc-1214-4ca0-8fb7-'
                    'aef2e29ff63a', 'view': 2}, frag
    assert parse_fragment(
        'https://x/List.aspx#isSubscriptionsPage=true') == \
        {'isSubscriptionsPage': True}
    assert parse_fragment(
        'https://x/List.aspx#isSharedWithMe=true'
        '&query=%22abc%22') == {'isSharedWithMe': True,
                                'query': 'abc'}

    # PanoptoList display_id / params construction.
    def list_display(query_params):
        folder_id = query_params.get('folderID')
        display_id = 'panopto_list'
        if query_params.get('isSubscriptionsPage'):
            display_id = 'subscriptions'
            if not query_params.get('subscribableTypes'):
                query_params['subscribableTypes'] = [0, 1, 2]
        elif query_params.get('isSharedWithMe'):
            display_id = 'sharedwithme'
        elif folder_id:
            display_id = folder_id
        if query_params.get('query'):
            display_id += f': query "{query_params["query"]}"'
        return display_id

    assert list_display({'folderID': 'abc'}) == 'abc'
    assert list_display({}) == 'panopto_list'
    sub_params = {'isSubscriptionsPage': True}
    assert list_display(sub_params) == 'subscriptions'
    assert sub_params['subscribableTypes'] == [0, 1, 2]
    assert list_display({'isSharedWithMe': True, 'query': 'abc'}) \
        == 'sharedwithme: query "abc"'
    params = {'sortColumn': 1, 'getFolderData': True,
              'includePlaylists': True, **{'folderID': 'abc',
                                           'maxResults': 10},
              'page': 0, 'maxResults': 250}
    assert params['maxResults'] == 250  # _PAGE_SIZE wins
    assert list(params) == ['sortColumn', 'getFolderData',
                            'includePlaylists', 'folderID',
                            'maxResults', 'page']

    # Playlist entries: non-Session items skipped.
    items = [{'TypeName': 'Session', 'Id': 'a'},
             {'TypeName': 'Folder', 'Id': 'b'},
             {'TypeName': 'Session', 'Id': 'c'}]
    assert [i['Id'] for i in items
            if i.get('TypeName') == 'Session'] == ['a', 'c']
    print('panopto: call_api errors, chapters/mhtml, format_note '
          'override, srt, get_first quirks, fragment/list OK')

    print('batch3b oracle: dispatch, niconicochannelplus, '
          'panopto OK')



"""Oracle for batch3 part C (rcs.py + rcti.py).

Plain-Python replication of key transformations in
batch3_draft_c.cpp / upstream rcs.py (RCSEmbeds, RCS, RCSVarious
+ RCSBaseIE) and rcti.py (RCTIPlus, RCTIPlusSeries, RCTIPlusTV
+ RCTIPlusBaseIE), using the same canned fixtures as
batch3_draft_c_test.cpp. No upstream import, no network.
Usage: python3 batch3_draft_c_oracle.py
Prints the expected values the C++ tests assert, and self-checks
the registration-order claim: order IS load-bearing in both
sites (RCSEmbeds before RCS because the (?!video-embed/)
lookahead is dropped; RCTIPlus before RCTIPlusSeries/TV because
their suitable() overrides cannot be ported) -- proven below by
dispatching every case upstream-style (lookahead + suitable
overrides, _extractors.py order) and C++-style (dropped
lookahead, registration order), plus reversed C++ order.
"""

import html
import re
from urllib.parse import urljoin, urlparse


def _drop_none(d):
    return {k: v for k, v in d.items() if v is not None}


# ---- dispatch / registration order ----
# Upstream _VALID_URL patterns verbatim (verbose form flattened).
_upstream = {
    'RCSEmbeds':
        r'https?://(?P<vid>video)\.(?P<cdn>(?:rcs|'
        r'(?:corriere\w+\.)?corriere|(?:gazzanet\.)?gazzetta)\.it)'
        r'/video-embed/(?P<id>[^/=&\?]+?)(?:$|\?)',
    'RCS':
        r'https?://(?P<vid>video|viaggi)\.(?P<cdn>'
        r'(?:corrieredelmezzogiorno\.|corrieredelveneto\.|'
        r'corrieredibologna\.|corrierefiorentino\.)?corriere\.it|'
        r'(?:gazzanet\.)?gazzetta\.it)'
        r'/(?!video-embed/)[^?#]+?/(?P<id>[^/\?]+)(?=\?|/$|$)',
    'RCSVarious':
        r'https?://www\.(?P<cdn>leitv\.it|youreporter\.it|'
        r'amica\.it)/(?:[^/]+/)?(?P<id>[^/]+?)(?:$|\?|/)',
    'RCTIPlus':
        r'https?://www\.rctiplus\.com/(?:programs/\d+?/.*?/)?'
        r'(?P<type>episode|clip|extra|live-event|missed-event)/'
        r'(?P<id>\d+)/(?P<display_id>[^/?#&]+)',
    'RCTIPlusSeries':
        r'https?://www\.rctiplus\.com/programs/(?P<id>\d+)/'
        r'(?P<display_id>[^/?#&]+)(?:/(?P<type>episodes|extras|'
        r'clips))?',
    'RCTIPlusTV':
        r'https?://www\.rctiplus\.com/((tv/(?P<tvname>\w+))|'
        r'(?P<eventname>live-event|missed-event))',
}
# C++ patterns: RCS lookaheads dropped/made consuming, the rest
# verbatim.
_cpp = dict(_upstream)
_cpp['RCS'] = (
    r'https?://(?P<vid>video|viaggi)\.(?P<cdn>'
    r'(?:corrieredelmezzogiorno\.|corrieredelveneto\.|'
    r'corrieredibologna\.|corrierefiorentino\.)?corriere\.it|'
    r'(?:gazzanet\.)?gazzetta\.it)'
    r'/[^?#]+?/(?P<id>[^/\?]+)(?:\?|/$|$)')
# _extractors.py order (upstream) vs registration order (C++).
_upstream_order = ['RCS', 'RCSEmbeds', 'RCSVarious',
                   'RCTIPlus', 'RCTIPlusSeries', 'RCTIPlusTV']
_cpp_order = ['RCSEmbeds', 'RCS', 'RCSVarious',
              'RCTIPlus', 'RCTIPlusSeries', 'RCTIPlusTV']


def _suitable_upstream(key, url):
    # RCTIPlusSeriesIE/RCTIPlusTVIE suitable() overrides.
    if key in ('RCTIPlusSeries', 'RCTIPlusTV') and \
            re.match(_upstream['RCTIPlus'], url):
        return None
    return re.match(_upstream[key], url)


def _dispatch(url, order, suitable):
    for key in order:
        m = suitable(key, url)
        if m:
            return key, m.groupdict()
    return None, {}


_cases = [
    ('https://video.rcs.it/video-embed/iodonna-0001585037',
     'RCSEmbeds', 'iodonna-0001585037'),
    ('https://video.gazzanet.gazzetta.it/video-embed/'
     'gazzanet-mo05-0000260789',
     'RCSEmbeds', 'gazzanet-mo05-0000260789'),
    ('https://video.gazzetta.it/video-embed/'
     '49612410-00ca-11eb-bcd8-30d4253e0140',
     'RCSEmbeds', '49612410-00ca-11eb-bcd8-30d4253e0140'),
    ('https://video.corriere.it/video-embed/abc-1234567890',
     'RCSEmbeds', 'abc-1234567890'),
    ('https://video.corriere.it/sport/formula-1/slug/'
     'b727632a-f9d0-11ea-91b0-38d50a849abb',
     'RCS', 'b727632a-f9d0-11ea-91b0-38d50a849abb'),
    ('https://viaggi.corriere.it/video/norvegia-slug/',
     'RCS', 'norvegia-slug'),
    ('https://video.corrieredelmezzogiorno.corriere.it/a/b',
     'RCS', 'b'),
    ('https://video.gazzanet.gazzetta.it/a/b?x=1', 'RCS', 'b'),
    ('https://www.leitv.it/benessere/mal-di-testa/',
     'RCSVarious', 'mal-di-testa'),
    ('https://www.youreporter.it/fiume-sesia-3-ottobre-2020/',
     'RCSVarious', 'fiume-sesia-3-ottobre-2020'),
    ('https://www.amica.it/video-post/saint-omer/',
     'RCSVarious', 'saint-omer'),
    ('https://www.rctiplus.com/programs/1259/kiko/episode/22124/'
     'untuk-lola', 'RCTIPlus', '22124'),
    ('https://www.rctiplus.com/missed-event/2507/slug',
     'RCTIPlus', '2507'),
    ('https://www.rctiplus.com/live-event/1/rcti',
     'RCTIPlus', '1'),
    ('https://www.rctiplus.com/programs/829/putri-untuk-pangeran',
     'RCTIPlusSeries', '829'),
    ('https://www.rctiplus.com/programs/615/inews-pagi/extras',
     'RCTIPlusSeries', '615'),
    ('https://www.rctiplus.com/tv/rcti', 'RCTIPlusTV', None),
    ('https://www.rctiplus.com/live-event', 'RCTIPlusTV', None),
    ('https://www.rctiplus.com/missed-event', 'RCTIPlusTV', None),
    ('https://example.com/video/123', None, None),
    ('https://video.rcs.it/other/abc', None, None),
    ('https://www.rctiplus.com/programs/', None, None),
]
for url, key, video_id in _cases:
    up_key, up_groups = _dispatch(url, _upstream_order,
                                  _suitable_upstream)
    assert up_key == key, (url, up_key, key)
    cpp_key, cpp_groups = _dispatch(
        url, _cpp_order,
        lambda k, u: re.match(_cpp[k], u))
    assert cpp_key == key, (url, cpp_key, key)
    if video_id is not None:
        assert up_groups.get('id') == video_id, (url, up_groups)
        assert cpp_groups.get('id') == video_id, (url, cpp_groups)
print(f'dispatch: {len(_cases)} cases, upstream == C++ order')

# Both overlaps are load-bearing: reversed C++ order (no
# lookahead, no suitable overrides) misdispatches.
_embed_url = 'https://video.corriere.it/video-embed/abc-1234567890'
_rev_key, _ = _dispatch(_embed_url, list(reversed(_cpp_order)),
                        lambda k, u: re.match(_cpp[k], u))
assert _rev_key == 'RCS', _rev_key
_episode_url = ('https://www.rctiplus.com/programs/1259/kiko/'
                'episode/22124/untuk-lola')
# Series before Plus (TV/Various/etc. cannot match it):
_series_first = ['RCTIPlusSeries', 'RCTIPlusTV', 'RCTIPlus',
                 'RCSEmbeds', 'RCS', 'RCSVarious']
_sf_key, _ = _dispatch(_episode_url, _series_first,
                       lambda k, u: re.match(_cpp[k], u))
assert _sf_key == 'RCTIPlusSeries', _sf_key
_live_url = 'https://www.rctiplus.com/live-event/1/rcti'
_tv_first = ['RCTIPlusTV', 'RCTIPlusSeries', 'RCTIPlus',
             'RCSEmbeds', 'RCS', 'RCSVarious']
_tf_key, _ = _dispatch(_live_url, _tv_first,
                       lambda k, u: re.match(_cpp[k], u))
assert _tf_key == 'RCTIPlusTV', _tf_key
# Residual suitable() breadth + the one dispatch deviation.
assert re.match(_cpp['RCS'], _embed_url)
assert not re.match(_upstream['RCS'], _embed_url)
assert re.match(_cpp['RCTIPlusSeries'], _episode_url)
assert _suitable_upstream('RCTIPlusSeries', _episode_url) is None
assert re.match(_cpp['RCTIPlusTV'], _live_url)
assert _suitable_upstream('RCTIPlusTV', _live_url) is None
_residual = 'https://video.corriere.it/video-embed/a/b'
assert _dispatch(_residual, _upstream_order,
                 _suitable_upstream)[0] is None
_r_key, _r_groups = _dispatch(
    _residual, _cpp_order, lambda k, u: re.match(_cpp[k], u))
assert (_r_key, _r_groups.get('id')) == ('RCS', 'b')
print('order: Embeds<RCS and Plus<Series/TV load-bearing; '
      'residual video-embed/a/b -> RCS (upstream: none)')

# ---- rcs: direct-id check (re.match prefix) ----
_UUID_RE = r'[\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-[\da-f]{12}'
_RCS_ID_RE = r'[\w-]+-\d{10}'


def _is_direct_id(video_id):
    return bool(re.match(_UUID_RE, video_id)
                or re.match(_RCS_ID_RE, video_id))


assert _is_direct_id('iodonna-0001585037')
assert _is_direct_id('b727632a-f9d0-11ea-91b0-38d50a849abb')
assert not _is_direct_id('norvegia-slug')
assert not _is_direct_id('mal-di-testa')
assert not _is_direct_id('saint-omer')
print('rcs direct-id: uuid/rcs-id go to video-json, slugs scrape')

# ---- rcs: _get_video_src ----
_MIGRATION_MAP = {
    'videoamica-vh.akamaihd': 'amica',
    'media2-amica-it.akamaized': 'amica',
    'corrierevam-vh.akamaihd': 'corriere',
    'media2vam-corriere-it.akamaized': 'corriere',
    'cormezzogiorno-vh.akamaihd': 'corrieredelmezzogiorno',
    'media2vam-mezzogiorno-corriere-it.akamaized':
        'corrieredelmezzogiorno',
    'corveneto-vh.akamaihd': 'corrieredelveneto',
    'media2vam-veneto-corriere-it.akamaized': 'corrieredelveneto',
    'corbologna-vh.akamaihd': 'corrieredibologna',
    'media2vam-bologna-corriere-it.akamaized': 'corrieredibologna',
    'corfiorentino-vh.akamaihd': 'corrierefiorentino',
    'media2vam-fiorentino-corriere-it.akamaized':
        'corrierefiorentino',
    'corinnovazione-vh.akamaihd': 'corriereinnovazione',
    'media2-gazzanet-gazzetta-it.akamaized': 'gazzanet',
    'videogazzanet-vh.akamaihd': 'gazzanet',
    'videogazzaworld-vh.akamaihd': 'gazzaworld',
    'gazzettavam-vh.akamaihd': 'gazzetta',
    'media2vam-gazzetta-it.akamaized': 'gazzetta',
    'videoiodonna-vh.akamaihd': 'iodonna',
    'media2-leitv-it.akamaized': 'leitv',
    'videoleitv-vh.akamaihd': 'leitv',
    'videoliving-vh.akamaihd': 'living',
    'media2-living-corriere-it.akamaized': 'living',
    'media2-oggi-it.akamaized': 'oggi',
    'videooggi-vh.akamaihd': 'oggi',
    'media2-quimamme-it.akamaized': 'quimamme',
    'quimamme-vh.akamaihd': 'quimamme',
    'videorunning-vh.akamaihd': 'running',
    'media2-style-corriere-it.akamaized': 'style',
    'style-vh.akamaihd': 'style',
    'videostyle-vh.akamaihd': 'style',
    'media2-stylepiccoli-it.akamaized': 'stylepiccoli',
    'stylepiccoli-vh.akamaihd': 'stylepiccoli',
    'doveviaggi-vh.akamaihd': 'viaggi',
    'media2-doveviaggi-it.akamaized': 'viaggi',
    'media2-vivimilano-corriere-it.akamaized': 'vivimilano',
    'vivimilano-vh.akamaihd': 'vivimilano',
    'media2-youreporter-it.akamaized': 'youreporter',
}
assert len(_MIGRATION_MAP) == 38
_MIME = {'application/x-mpegurl': 'm3u8', 'audio/mpeg': 'mp3',
         'video/mp4': 'mp4'}


def _get_video_src(video):
    profile = video.get('mediaProfile') or {}
    geoblocking = profile.get('geoblocking')
    for source in profile.get('mediaFile') or []:
        if not isinstance(source, dict) \
                or not source.get('mimeType'):
            continue  # traverse_obj lambda filter
        url = source['value']
        for s, r in (
            ('media2vam.corriere.it.edgesuite.net',
             'media2vam-corriere-it.akamaized.net'),
            ('media.youreporter.it.edgesuite.net',
             'media-youreporter-it.akamaized.net'),
            ('corrierepmd.corriere.it.edgesuite.net',
             'corrierepmd-corriere-it.akamaized.net'),
            ('media2vam-corriere-it.akamaized.net/fcs.quotidiani/'
             'vr/videos/', 'video.corriere.it/vr360/videos/'),
            ('http://', 'https://'),
        ):
            url = url.replace(s, r)
        type_ = _MIME.get(source['mimeType'])
        if type_ == 'm3u8' and '-vh.akamaihd' in url:
            m = re.search(
                r'(?:https?:)?//(?P<host>[\w\.\-]+)\.net/i'
                r'(?P<path>.+)$', url)
            if m:
                url = (f'https://vod.rcsobjects.it/hls/'
                       f'{_MIGRATION_MAP[m.group("host")]}'
                       f'{m.group("path")}')
        if geoblocking or (type_ == 'm3u8'
                           and 'fcs.quotidiani_!' in url):
            url = url.replace('vod.rcsobjects', 'vod-it.rcsobjects')
        if type_ == 'm3u8' and 'vod' in url:
            url = url.replace('.csmil', '.urlset')
        if type_ == 'mp3':
            url = url.replace(
                'media2vam-corriere-it.akamaized.net',
                'vod.rcsobjects.it/corriere')
        yield {'type': type_, 'url': url,
               'bitrate': source.get('bitrate')}


_embed_video = {
    'title': 'Madonna',
    'description': '<p>Sky <b>Arte</b> &amp; co</p>',
    'provider': None,
    'mediaProfile': {'geoblocking': False, 'mediaFile': [
        {'mimeType': 'application/x-mpegurl',
         'value': 'http://vod.rcsobjects.it/hls/corriere/'
                  'foo.mp4.csmil/master.m3u8'},
        {'mimeType': 'audio/mpeg', 'bitrate': 128,
         'value': 'http://media2vam-corriere-it.akamaized.net/'
                  'audio.mp3'},
        {'mimeType': 'video/mp4',
         'value': 'https://cdn.example.com/ignored.mp4'},
        {'value': 'https://cdn.example.com/no-mime'},
    ]},
}
_srcs = list(_get_video_src(_embed_video))
assert [s['type'] for s in _srcs] == ['m3u8', 'mp3', 'mp4'], _srcs
assert _srcs[0]['url'] == (
    'https://vod.rcsobjects.it/hls/corriere/foo.mp4.urlset/'
    'master.m3u8')
assert _srcs[1]['url'] == (
    'https://vod.rcsobjects.it/corriere/audio.mp3')
assert _srcs[1]['bitrate'] == 128
# mp4 sources yield no format upstream (_create_formats).
assert [s['type'] for s in _srcs
        if s['type'] in ('m3u8', 'mp3')] == ['m3u8', 'mp3']

_uuid_video = {
    'title': 'Vettel', 'description': '',
    'htmlDescription': '<p>Leclerc</p>', 'provider': 'Corriere Tv',
    'mediaProfile': {'geoblocking': True, 'mediaFile': [
        {'mimeType': 'application/x-mpegurl',
         'value': 'https://corrierevam-vh.akamaihd.net/i/corriere/'
                  'old.csmil/master.m3u8'},
        {'mimeType': 'application/x-mpegurl',
         'value': 'https://vod.rcsobjects.it/hls/'
                  'fcs.quotidiani_!/geo.m3u8'},
    ]},
}
_srcs = list(_get_video_src(_uuid_video))
assert _srcs[0]['url'] == (
    'https://vod-it.rcsobjects.it/hls/corriere/corriere/'
    'old.urlset/master.m3u8'), _srcs[0]
assert _srcs[1]['url'] == (
    'https://vod-it.rcsobjects.it/hls/fcs.quotidiani_!/geo.m3u8')
print('rcs sources: migration/geoblock/csmil/mp3 rewrites match')

# ---- rcs: _create_http_formats URL derivation ----
# Upstream re.sub vs the C++ manual equivalent (replicated).
def _http_url_cpp(url):
    start = 0
    while start < len(url):
        scheme = url.find('://', start)
        if scheme < 0:
            break
        begin = scheme
        while begin > start and url[begin - 1].isalpha():
            begin -= 1
        proto = url[begin:scheme]
        host_end = url.find('/', scheme + 3)
        if proto in ('http', 'https') and host_end >= 0 and \
                url[host_end:host_end + 5] == '/hls/':
            path_begin = host_end + 5
            mp4 = url.find('.mp4', path_begin)
            while mp4 >= 0:
                if mp4 == path_begin:
                    mp4 = url.find('.mp4', mp4 + 1)
                    continue
                mid = url[path_begin:mp4 + 4]
                if '?' in mid or '#' in mid:
                    break
                if mp4 + 4 >= len(url):
                    break
                return url[:host_end] + '/' + mid
        start = scheme + 3
    return url


for variant, expected in [
    ('https://vod.rcsobjects.it/hls/corriere/foo.mp4/'
     'chunklist.m3u8',
     'https://vod.rcsobjects.it/corriere/foo.mp4'),
    ('https://vod.rcsobjects.it/hls/corriere/foo.mp4/'
     'chunklist2.m3u8?x=1',
     'https://vod.rcsobjects.it/corriere/foo.mp4'),
    ('https://vod-it.rcsobjects.it/hls/corriere/old.mp4/chunk.m3u8',
     'https://vod-it.rcsobjects.it/corriere/old.mp4'),
    ('https://vod-it.rcsobjects.it/hls/plain.m3u8',
     'https://vod-it.rcsobjects.it/hls/plain.m3u8'),
    ('https://cdn.example.com/rcti/480.m3u8',
     'https://cdn.example.com/rcti/480.m3u8'),
    # .+ after .mp4 is required upstream.
    ('https://vod.rcsobjects.it/hls/corriere/foo.mp4',
     'https://vod.rcsobjects.it/hls/corriere/foo.mp4'),
    # First .mp4 wins (lazy [^?#]+?).
    ('https://vod.rcsobjects.it/hls/a.mp4/b.mp4/c',
     'https://vod.rcsobjects.it/a.mp4'),
]:
    upstream = re.sub(r'(https?://[^/]+)/hls/([^?#]+?\.mp4).+',
                      r'\g<1>/\g<2>', variant)
    assert upstream == expected, (variant, upstream)
    assert _http_url_cpp(variant) == expected, variant
assert 'hls-2000'.replace('hls-', 'https-') == 'https-2000'
print('rcs http formats: derivation matches re.sub on 7 cases')

# ---- rcs: embed extraction + sanitize ----
_webpage = (
    '<iframe src="//video.corriere.it/video-embed/'
    'proto-relative-0000000001"></iframe>'
    '<div data-frame-src="https://video.gazzetta.it/video-embed/'
    'gazzanet-mo05-0000260789?foo=bar"></div>')
_upstream_embed = (
    r'(?:data-frame-src=|<iframe[^\n]+src=)(["\'])'
    r'(?P<url>(?:https?:)?//video\.(?:rcs|'
    r'(?:corriere\w+\.)?corriere|(?:gazzanet\.)?gazzetta)'
    r'\.it/video-embed/.+?)\1')
_cpp_embed = (
    r'(?:data-frame-src=|<iframe[^\n]+src=)'
    r'(?:"((?:https?:)?//video\.(?:rcs|'
    r'(?:corriere\w+\.)?corriere|(?:gazzanet\.)?gazzetta)'
    r'\.it/video-embed/.+?)"'
    r"|'((?:https?:)?//video\.(?:rcs|"
    r'(?:corriere\w+\.)?corriere|(?:gazzanet\.)?gazzetta)'
    r"\.it/video-embed/.+?)')")
_up_candidates = [m.group('url')
                  for m in re.finditer(_upstream_embed, _webpage)]
_cpp_candidates = [m.group(1) or m.group(2)
                   for m in re.finditer(_cpp_embed, _webpage)]
assert _up_candidates == _cpp_candidates, _cpp_candidates


def _sanitize_embed(url):
    if url.startswith('//'):
        url = 'https:' + url
    base = re.match(r'https?://[^?#]+/', url).group()
    basename = urlparse(url).path.strip('/').split('/')[-1]
    return urljoin(base, basename)


def _extract_embed_url(webpage):
    for cand in _cpp_candidates:
        cand = html.unescape(cand)
        # urljoin(None, cand) leaves it as-is; suitable() filters.
        if re.match(_upstream['RCSEmbeds'], cand):
            return _sanitize_embed(cand)
    return None


assert _extract_embed_url(_webpage) == (
    'https://video.gazzetta.it/video-embed/'
    'gazzanet-mo05-0000260789')
print('rcs embed fallback: protocol-relative skipped, '
      'query stripped')

# ---- rcs: fragment-includes json_url search ----
_page = ("<meta name=\"description\" content=\"Fiume desc\">"
         "<script>url = '//video.rcs.it/fragment-includes/"
         "video-includes/abc.json';</script>")
_up_json = re.search(
    r"""url\s*=\s*(["'])(?P<url>(?:https?:)?//video\.rcs\.it"""
    r"""/fragment-includes/video-includes/[^"']+?\.json)\1;""",
    _page)
_cpp_json = re.search(
    r"""url\s*=\s*(?:"((?:https?:)?//video\.rcs\.it"""
    r"""/fragment-includes/video-includes/[^"']+?\.json)\""""
    r"""|'((?:https?:)?//video\.rcs\.it"""
    r"""/fragment-includes/video-includes/[^"']+?\.json)');""",
    _page)
assert _up_json.group('url') == (
    '//video.rcs.it/fragment-includes/video-includes/abc.json')
assert (_cpp_json.group(1) or _cpp_json.group(2)) == \
    _up_json.group('url')
assert 'https:' + _up_json.group('url') == (
    'https://video.rcs.it/fragment-includes/video-includes/'
    'abc.json')
print('rcs json_url: quote-alternation rewrite equivalent')

# ---- rcs: info dicts (null-drop) ----
def _clean_html(text):
    if text is None:
        return None
    text = re.sub(r'\s+', ' ', text)
    text = re.sub(r'<.*?>', '', text)
    return html.unescape(text).strip()


_info = _drop_none({
    'id': 'iodonna-0001585037', 'display_id': None,
    'title': _embed_video['title'],
    'description': _clean_html(_embed_video['description']),
    'uploader': _embed_video['provider'] or 'rcs.it',
})
assert _info == {'id': 'iodonna-0001585037', 'title': 'Madonna',
                 'description': 'Sky Arte & co',
                 'uploader': 'rcs.it'}, _info
_desc = (_clean_html(_uuid_video['description'])
         or _clean_html(_uuid_video['htmlDescription']))
assert _desc == 'Leclerc'
print(f'rcs info: {_info}')

# ---- rcti: _call_api / initialize ----
def _call_api(payload, ie_name='RCTIPlus'):
    code = (payload.get('status') or {}).get('code', 0) \
        if isinstance(payload.get('status'), dict) else 0
    if code != 0:
        raise ValueError(
            f"{ie_name} said: "
            f"{payload['status']['message_client']}")
    return payload.get('data'), payload.get('meta')


assert _call_api({'status': {'code': 0}, 'data': {'a': 1},
                  'meta': None}) == ({'a': 1}, None)
try:
    _call_api({'status': {'code': 1,
                          'message_client': 'Video not found'},
               'data': None})
    raise AssertionError('expected API error')
except ValueError as e:
    assert str(e) == 'RCTIPlus said: Video not found'
    assert 'not found' in str(e)  # Series substring check
print('rcti call_api: status code / said-message match')

# ---- rcti: RCTIPlus fields ----
def _dict_get(d, keys):
    for k in keys:
        if d.get(k):
            return d[k]
    return None


def _try_less(d, a, b):
    try:
        return d[a] < d[b]
    except Exception:
        return None


_video_json = {'url': 'https://cdn.example.com/rcti/master.m3u8',
               'product_id': 'v_e22124', 'current_date': 100,
               'live_at': 50, 'start_date': 40,
               'program_title': 'Fallback Series',
               'tv_name': 'RCTI', 'tv_id': 1}
_video_meta = {'title': 'Untuk Lola', 'summary': 'Ep summary',
               'release_date': 1615978800, 'duration': 1400,
               'genre': 'Drama', 'star_rating': 4.5,
               'program_title': 'Kiko : Untuk Lola', 'season': 1,
               'episode': 1, 'portrait_image': '/portrait.jpg',
               'landscape_image': '/landscape.jpg'}
_is_upcoming = _try_less(_video_json, 'current_date', 'live_at')
assert _is_upcoming is False
assert _try_less({'current_date': 100, 'live_at': 200},
                 'current_date', 'live_at') is True
assert _try_less({'product_id': 'v_lt1'},
                 'current_date', 'live_at') is None
assert _try_less({'current_date': 'x', 'live_at': 1},
                 'current_date', 'live_at') is None
_image_path = 'https://static.example.com/media/'
_thumbs = [{'id': k, 'url': f'{_image_path}{2000}{_video_meta[k]}'}
           for k in ('portrait_image', 'landscape_image')]
assert _thumbs[0]['url'] == (
    'https://static.example.com/media/2000/portrait.jpg')
assert _dict_get({'title': None, 'name': ''},
                 ('title', 'name')) is None
assert _dict_get({'content_name': 'Make A Wish'},
                 ('content_name', 'assets_name')) == 'Make A Wish'
_info = _drop_none({
    'id': _video_meta.get('product_id')
    or _video_json.get('product_id'),
    'title': _dict_get(_video_meta, ('title', 'name')),
    'display_id': 'untuk-lola',
    'description': _video_meta.get('summary'),
    'timestamp': _video_meta.get('release_date')
    or _video_json.get('start_date'),
    'duration': _video_meta.get('duration'),
    'categories': [_video_meta['genre']],
    'average_rating': _video_meta.get('star_rating'),
    'series': _video_meta.get('program_title')
    or _video_json.get('program_title'),
    'season_number': _video_meta.get('season'),
    'episode_number': _video_meta.get('episode'),
    'channel': _video_json.get('tv_name'),
    'channel_id': str(_video_json.get('tv_id')),
    'is_live': False, 'was_live': False,
    'live_status': None,
    'release_timestamp': _video_json.get('live_at'),
})
assert _info['id'] == 'v_e22124' and _info['channel_id'] == '1'
assert 'live_status' not in _info and _info['is_live'] is False
# Referer setdefault only for akamaized/cloudfront format urls.
for fmt_url, expect_referer in [
        ('https://x.akamaized.net/rcti/480.m3u8', True),
        ('https://d123.cloudfront.net/rcti/480.m3u8', True),
        ('https://cdn.example.com/rcti/480.m3u8', False)]:
    fmt = {'url': fmt_url}
    if 'akamaized' in fmt_url or 'cloudfront' in fmt_url:
        fmt.setdefault('http_headers', {})['Referer'] = \
            'https://www.rctiplus.com/'
    assert ('http_headers' in fmt) == expect_referer
# appierid / Conviva session shape (public client constants).
assert re.fullmatch(r'23984824_\d{1,11}', '23984824_123456789')
_conviva = {'t': 'CwsSessionHb', 'clid': '0', 'sid': 0, 'seq': 0,
            'caps': 0, 'sf': 7, 'sdk': True}
assert list(_conviva) == ['t', 'clid', 'sid', 'seq', 'caps', 'sf',
                          'sdk']
print(f'rcti episode info: id={_info["id"]} '
      f'title={_info["title"]!r} thumbs={len(_thumbs)}')

# ---- rcti: series metadata + pagination ----
_AGE_RATINGS = {'S-SU': 2, 'SU': 2, 'P': 2, 'A': 7, 'R': 13,
                'R-R/1': 17, 'D': 18}
assert _AGE_RATINGS['R-R/1'] == 17 and _AGE_RATINGS['R'] == 13


def _strip_names(items):
    # traverse_obj(..., expected_type=strip_or_none or None)
    out = []
    for item in items or []:
        name = item.get('name') if isinstance(item, dict) else None
        stripped = name.strip() if isinstance(name, str) else None
        if stripped:
            out.append(stripped)
    return out


_series_meta = {
    'title': 'Putri Untuk Pangeran', 'summary': 'Series summary',
    'age_restriction': [{'code': 'R-R/1'}],
    'starring': [{'name': ' Verrel '}, {'name': ''}],
    'creator': [{'name': 'Creator'}],
    'writer': [{'name': 'Writer'}],
    'tag': [{'name': ' drama '}, {'name': '  '}],
}
_cast = (_strip_names(_series_meta['starring'])
         + _strip_names(_series_meta['creator'])
         + _strip_names(_series_meta['writer']))
assert _cast == ['Verrel', 'Creator', 'Writer'], _cast
assert _strip_names(_series_meta['tag']) == ['drama']
assert _strip_names(None) == []  # cast/tags [] when absent

# Pagination: page=0 probe for total_page, then pages 1..total.
_pages = {0: ([], 2), 1: (['ep_one'], 2), 2: (['ep_two'], 2)}
_fetched = []


def _entries(pages):
    total = pages[0][1]
    _fetched.append(0)
    if total <= 0:
        return []
    out = []
    for page in range(1, total + 1):
        _fetched.append(page)
        out.extend(pages[page][0])
    return out


assert _entries(_pages) == ['ep_one', 'ep_two']
assert _fetched == [0, 1, 2]
assert 'ep_one'.replace('_', '-') == 'ep-one'
# Entry/playlist assembly for the full-series fixture.
_entry_ids = ['ep-one', 'ep-two', 'ep-three', 'extra-one']
assert len(_entry_ids) == 4  # 2 (S1) + 1 (S2) + 1 extra, clips 404
print(f'rcti series: cast={_cast} age=17 entries={_entry_ids}')

# ---- rcti: TV url_result ----
_tv_page = ("<script>var x = {url: 'https://api.rctiplus.com/"
            "api/v1/live-event/1/url'};</script>")
_m = re.search(
    r'url\s*:\s*["\']https://api\.rctiplus\.com/api/v./'
    r'(?P<type>[^/]+)/(?P<id>\d+)/url', _tv_page)
assert (_m.group('type'), _m.group('id')) == ('live-event', '1')
assert (f'https://www.rctiplus.com/{_m.group("type")}/'
        f'{_m.group("id")}/rcti') == \
    'https://www.rctiplus.com/live-event/1/rcti'
print('rcti tv: live-event/1/rcti url_result matches')

print('oracle batch3_c: all checks passed')

if __name__ == '__main__':
    _part_a()
    _part_b()
    print('oracle batch3: all parts passed')
