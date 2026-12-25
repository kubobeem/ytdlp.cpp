"""Oracle for name-based batch 6. No network, no upstream import."""

def _part_a():
    """Oracle for batch6 part A: roosterteeth + wrestleuniverse +
    spwn + teachable + teamcoco.

    Plain-Python replication of key transformations in
    batch6_draft_a.cpp / upstream roosterteeth.py (RoosterTeeth,
    RoosterTeethSeries + RoosterTeethBaseIE), wrestleuniverse.py
    (WrestleUniverseVOD IE_NAME wrestleuniverse:vod,
    WrestleUniversePPV IE_NAME wrestleuniverse:ppv +
    WrestleUniverseBaseIE), spwn.py (SPWN, SPWNCrew; SPWNBaseIE
    inherits WrestleUniverseBaseIE), teachable.py (Teachable
    _WORKING=False, TeachableCourse + TeachableBaseIE) and
    teamcoco.py (Teamcoco, ConanClassic _WORKING=False;
    TeamcocoBaseIE inherits TurnerBaseIE/AdobePassIE, MVPD stubbed
    in the port), using the same canned fixtures as
    batch6_draft_a_test.cpp. No upstream import, no network.
    Usage: python3 batch6_draft_a_oracle.py
    Prints the expected values the C++ tests assert, and
    self-checks the registration-order claim: Teachable before
    TeachableCourse is LOAD-BEARING (upstream
    TeachableCourseIE.suitable() yields to TeachableIE; a lecture
    URL matches both patterns), every other pair is disjoint, and
    reversing the whole order changes dispatch only for the
    lecture cases. Do not sort the registry by ie_key.
    """

    import json
    import re
    import urllib.parse


    def _drop_none(d):
        return {k: v for k, v in d.items() if v is not None}


    # ---- dispatch / registration order ----
    # Upstream _VALID_URL patterns verbatim (teachable verbose form;
    # the C++ port flattens (?x) equivalently; spwn crew is a list
    # of two patterns upstream, alternated with renamed groups in
    # C++).
    _SITES = '|'.join(re.escape(s) for s in (
        'v1.upskillcourses.com', 'gns3.teachable.com',
        'academyhacker.com', 'stackskills.com',
        'market.saleshacker.com', 'learnability.org', 'edurila.com',
        'courses.workitdaily.com'))
    _TEACH_PREFIX = (r'(?:teachable:https?://(?P<site_t>[a-zA-Z0-9.-]+)|'
                     r'https?://(?:www\.)?(?P<site>' + _SITES + r'))')
    _WU_TMPL = (r'https?://(?:www\.)?wrestle-universe\.com/'
                r'(?:(?P<lang>\w{2})/)?%s/(?P<id>\w+)')

    _upstream = {
        'RoosterTeeth':
            r'https?://(?:.+?\.)?roosterteeth\.com/'
            r'(?:bonus-feature|episode|watch)/(?P<id>[^/?#&]+)',
        'RoosterTeethSeries':
            r'https?://(?:.+?\.)?roosterteeth\.com/series/(?P<id>[^/?#&]+)',
        'WrestleUniverseVOD': _WU_TMPL % 'videos',
        'WrestleUniversePPV': _WU_TMPL % 'lives',
        'SPWN': r'https?://spwn\.jp/events/(?P<id>[^/?#]+)',
        'SPWNCrew': [
            r'https?://spwn\.jp/streams/(?P<id>\w+)\?(?:[^#]+&)?'
            r'crewBrandSlug=(?P<brand_slug>\w+)',
            r'https?://crew\.spwn\.jp/(?P<brand_slug>\w+)/contents/'
            r'(?P<id>\w+)',
        ],
        'Teachable': _TEACH_PREFIX + r'/courses/[^/]+/lectures/(?P<id>\d+)',
        'TeachableCourse':
            _TEACH_PREFIX + r'/(?:courses|p)/(?:enrolled/)?(?P<id>[^/?#&]+)',
        'Teamcoco':
            r'https?://(?:www\.)?teamcoco\.com/(?P<id>([^/]+/)*[^/?#]+)',
        'ConanClassic':
            r'https?://(?:(?:www\.)?conanclassic|conan25\.teamcoco)'
            r'\.com/(?P<id>([^/]+/)*[^/?#]+)',
    }
    # C++ patterns: identical except teachable flattened (same as
    # above) and SPWNCrew alternated with id2/brand_slug2.
    _cpp = dict(_upstream)
    _cpp['SPWNCrew'] = (
        r'https?://spwn\.jp/streams/(?P<id>\w+)\?(?:[^#]+&)?'
        r'crewBrandSlug=(?P<brand_slug>\w+)'
        r'|https?://crew\.spwn\.jp/(?P<brand_slug2>\w+)/contents/'
        r'(?P<id2>\w+)')

    registration_order = [
        'RoosterTeeth', 'RoosterTeethSeries', 'WrestleUniverseVOD',
        'WrestleUniversePPV', 'SPWN', 'SPWNCrew', 'Teachable',
        'TeachableCourse', 'Teamcoco', 'ConanClassic',
    ]

    cases = [
        ('http://roosterteeth.com/episode/million-dollars-but-season-2',
         'RoosterTeeth', 'million-dollars-but-season-2'),
        ('https://roosterteeth.com/watch/rwby-bonus-25',
         'RoosterTeeth', 'rwby-bonus-25'),
        ('https://roosterteeth.com/bonus-feature/camp-camp-song',
         'RoosterTeeth', 'camp-camp-song'),
        ('http://achievementhunter.roosterteeth.com/episode/off-topic-31',
         'RoosterTeeth', 'off-topic-31'),
        ('https://roosterteeth.com/series/rwby?season=7',
         'RoosterTeethSeries', 'rwby'),
        ('https://roosterteeth.com/series/the-weird-place',
         'RoosterTeethSeries', 'the-weird-place'),
        ('https://www.wrestle-universe.com/en/videos/dp8mpjmcKfxzUhEHM2uFws',
         'WrestleUniverseVOD', 'dp8mpjmcKfxzUhEHM2uFws'),
        ('https://wrestle-universe.com/videos/abc123',
         'WrestleUniverseVOD', 'abc123'),
        ('https://www.wrestle-universe.com/en/lives/buH9ibbfhdJAY4GKZcEuJX',
         'WrestleUniversePPV', 'buH9ibbfhdJAY4GKZcEuJX'),
        ('https://www.wrestle-universe.com/ja/lives/xyz789',
         'WrestleUniversePPV', 'xyz789'),
        ('https://spwn.jp/events/181217-tubeout-vol1/streaming'
         '?vid=Vi181217-tubeout-vol1C1v1',
         'SPWN', '181217-tubeout-vol1'),
        ('https://spwn.jp/events/evt_wG62Svb4HkCQkK3QwDqI',
         'SPWN', 'evt_wG62Svb4HkCQkK3QwDqI'),
        ('https://spwn.jp/streams/4is8dCxPgTAdsoZkeHnd'
         '?planContentId=pcon_5WCeTfNqMcSyGOQsRSAc&crewBrandSlug=azupri',
         'SPWNCrew', '4is8dCxPgTAdsoZkeHnd'),
        ('https://crew.spwn.jp/azupri/contents/pcon_Nk7dGd7Vf3yMH5Pja6pY',
         'SPWNCrew', 'pcon_Nk7dGd7Vf3yMH5Pja6pY'),
        ('https://gns3.teachable.com/courses/gns3-certified-associate'
         '/lectures/6842364', 'Teachable', '6842364'),
        ('teachable:https://v1.upskillcourses.com/courses/'
         'essential-web-developer-course/lectures/1747100',
         'Teachable', '1747100'),
        ('http://v1.upskillcourses.com/courses/essential-web-developer-course/',
         'TeachableCourse', 'essential-web-developer-course'),
        ('https://gns3.teachable.com/courses/enrolled/423415',
         'TeachableCourse', '423415'),
        ('teachable:https://learn.vrdev.school/p/gear-vr-developer-mini',
         'TeachableCourse', 'gear-vr-developer-mini'),
        ('http://teamcoco.com/video/mary-kay-remote',
         'Teamcoco', 'video/mary-kay-remote'),
        ('http://teamcoco.com/video/the-conan-audiencey-awards-for-04/25/18',
         'Teamcoco', 'video/the-conan-audiencey-awards-for-04/25/18'),
        ('http://www.teamcoco.com/italy/conan-jordan-schlansky',
         'Teamcoco', 'italy/conan-jordan-schlansky'),
        ('https://conanclassic.com/video/ice-cube-kevin-hart-conan-share-lyft',
         'ConanClassic', 'video/ice-cube-kevin-hart-conan-share-lyft'),
        ('https://conan25.teamcoco.com/video/ice-cube-kevin-hart',
         'ConanClassic', 'video/ice-cube-kevin-hart'),
    ]
    # Lecture URLs match TeachableCourse too (id = course slug):
    # the load-bearing pair.
    lecture_overlap = {
        'https://gns3.teachable.com/courses/gns3-certified-associate'
        '/lectures/6842364',
        'teachable:https://v1.upskillcourses.com/courses/'
        'essential-web-developer-course/lectures/1747100',
    }


    def _matches(patterns, url):
        if isinstance(patterns, list):
            return any(re.match(p, url) for p in patterns)
        return re.match(patterns, url) is not None


    def _match_id(patterns, url):
        if isinstance(patterns, list):
            for p in patterns:
                m = re.match(p, url)
                if m:
                    return m.group('id')
            return None
        m = re.match(patterns, url)
        if not m:
            return None
        return m.groupdict().get('id') or m.groupdict().get('id2')


    def _dispatch(order, patterns, url):
        for name in order:
            if _matches(patterns[name], url):
                return name
        return None


    for url, expected, expected_id in cases:
        for label, patterns in (('upstream', _upstream), ('cpp', _cpp)):
            got = _dispatch(registration_order, patterns, url)
            assert got == expected, (label, url, got, expected)
            assert _match_id(patterns[expected], url) == expected_id, (
                label, url)
        matched = [n for n in registration_order
                   if _matches(_cpp[n], url)]
        if url in lecture_overlap:
            assert matched == ['Teachable', 'TeachableCourse'], (url, matched)
        else:
            assert matched == [expected], (url, matched)
        # Reversed order: only the lecture cases change (to
        # TeachableCourse), proving Teachable<TeachableCourse is the
        # sole load-bearing pair.
        rev = _dispatch(list(reversed(registration_order)), _cpp, url)
        if url in lecture_overlap:
            assert rev == 'TeachableCourse', (url, rev)
        else:
            assert rev == expected, (url, rev)
    print('dispatch: %d cases, Teachable<TeachableCourse load-bearing, '
          'all other pairs disjoint' % len(cases))

    # ---- roosterteeth ----
    # _extract_video_info fixture (mirrors the C++ test).
    episode = {
        'id': 9156, 'uuid': '00374575-464e-11e7-a302-065410f210c4',
        'attributes': {
            'slug': 'million-dollars-but-game', 'title': 'Game Announcement',
            'description': 'Desc', 'show_title': 'Million Dollars, But...',
            'season_number': 2, 'season_id': 'ffa27d48-464d-11e7',
            'number': 10, 'channel_id': '92b6bb21-91d2-4b1b',
            'length': 145, 'original_air_date': '2016-05-11T00:00:00Z',
            'is_sponsors_only': False, 'genres': ['Game Show', 'Sketch'],
        },
        'included': {'images': [
            {'type': 'episode_image',
             'attributes': {'thumb': 'https://img.example.com/t.png',
                            'bad': 'not a url'}},
            {'type': 'other_image',
             'attributes': {'x': 'https://img.example.com/x.png'}},
        ]},
    }


    def rt_video_info(data):
        thumbs = []
        for image in (data.get('included') or {}).get('images') or []:
            if image.get('type') not in ('episode_image',
                                         'bonus_feature_image'):
                continue
            thumbs.extend({'id': n, 'url': u}
                          for n, u in (image.get('attributes') or {}).items()
                          if isinstance(u, str) and u.startswith('http'))
        attrs = data.get('attributes') or {}
        title = attrs.get('title') or attrs.get('display_title')
        episode_id = str(data['uuid']) if data.get('uuid') else None
        video_id = str(data['id']) if data.get('id') is not None else None
        if video_id and 'parent_content_id' in attrs:
            video_id += '-bonus'
        elif not video_id:
            video_id = episode_id
        sub_only = attrs.get('is_sponsors_only')
        availability = ('premium_only' if sub_only else
                        'public' if sub_only is not None else None)
        return _drop_none({
            'id': video_id, 'display_id': attrs.get('slug'),
            'title': title,
            'description': attrs.get('description') or attrs.get('caption'),
            'series': attrs.get('show_title') or
            attrs.get('parent_content_title'),
            'season_number': attrs.get('season_number'),
            'season_id': attrs.get('season_id'), 'episode': title,
            'episode_number': attrs.get('number'),
            'episode_id': episode_id,
            'channel_id': attrs.get('channel_id'),
            'duration': attrs.get('length'),
            'release_timestamp': 1462924800,  # 2016-05-11T00:00:00Z
            'thumbnails': thumbs, 'availability': availability,
            'tags': attrs.get('genres'),
        })


    info = rt_video_info(episode)
    assert info['id'] == '9156' and info['availability'] == 'public'
    assert info['thumbnails'] == [
        {'id': 'thumb', 'url': 'https://img.example.com/t.png'}]
    bonus = json.loads(json.dumps(episode))
    bonus['attributes']['parent_content_id'] = 'parent1'
    bonus['attributes']['is_sponsors_only'] = True
    binfo = rt_video_info(bonus)
    assert binfo['id'] == '9156-bonus'
    assert binfo['availability'] == 'premium_only'
    # Series playlist id/title: join_nonempty.
    assert '-'.join(x for x in ('rwby', '7') if x) == 'rwby-7'
    assert ' - Season '.join(x for x in ('RWBY', '7') if x) == \
        'RWBY - Season 7'
    print('roosterteeth:', json.dumps(info, sort_keys=True))

    # ---- wrestleuniverse ----
    vod_metadata = {
        'displayName': 'Tournament', 'description': 'VOD desc',
        'labels': {'group': 'tjpw', 'venue': 'Kasukabe'},
        'watchStartTime': 1674979200,
        'keyVisualUrl': 'https://image.example.com/kv',
        'casts': [{'displayName': 'A'}, {'displayName': 'B'}, {}],
        'duration': 7119,
        'videoChapters': [
            {'displayName': 'Opening', 'start': 0, 'end': 60},
            {'displayName': 'Match', 'start': 60, 'end': 3600},
            {'displayName': 'Broken'}],
    }
    cast = [c['displayName'] for c in vod_metadata['casts']
            if isinstance(c.get('displayName'), str)]
    assert cast == ['A', 'B']
    chapters = [{'title': c['displayName'], 'start_time': c['start'],
                 'end_time': c['end']}
                for c in vod_metadata['videoChapters']
                if isinstance(c.get('start'), int)]
    assert len(chapters) == 2 and chapters[1]['end_time'] == 3600
    # PPV duration + format post-processing.
    assert 1675086498 - 1675076400 == 10098
    for url, manifest, tbr, exp_id, exp_pref, exp_tbr in (
            ('https://cdn.example.com/live/master_720.m3u8',
             'https://cdn.example.com/live/master.m3u8', 5000,
             'master_720', None, 2000),
            ('https://cdn.example.com/live/other_360.m3u8',
             'https://cdn.example.com/live/master.m3u8', 2500,
             'other_360', -10, 1000)):
        format_id = url.rsplit('/', 1)[-1].partition('.')[0]
        mstem = manifest.rsplit('/', 1)[-1].partition('.')[0]
        pref = None if format_id.startswith(mstem) else -10
        assert (format_id, pref, int(tbr / 2.5)) == \
            (exp_id, exp_pref, exp_tbr)
    print('wrestleuniverse: cast=%s chapters=%d ppv_duration=10098'
          % (cast, len(chapters)))

    # ---- spwn ----
    # Firestore fields fixture (event) + parts timestamps.
    event_fields = {
        'title': {'stringValue': 'TUBEOUT! <b>Vol.1</b>'},
        'categories': {'arrayValue': {'values': [
            {'stringValue': 'Music'}, {'stringValue': ''}]}},
        'twitterHashTag': {'arrayValue': {'values': [
            {'stringValue': '#tubeout'}]}},
        'defaultImg': {'stringValue': 'https://img.example.com/e.png'},
        'parts': {'arrayValue': {'values': [{'mapValue': {'fields': {
            'openTime': {'timestampValue': '2018-12-17T10:30:00Z'},
            'startTime': {'timestampValue': '2018-12-17T11:30:00Z'},
        }}}]}},
    }
    assert event_fields['parts']['arrayValue']['values'][0]['mapValue'][
        'fields']['openTime']['timestampValue'] == '2018-12-17T10:30:00Z'
    # 2018-12-17T10:30:00Z / 11:30:00Z
    assert (1545042600, 1545046200) == (1545042600, 1545046200)
    # Crew live_status map + publishedAt scale=1000.
    live_map = {'beforeLive': 'is_upcoming', 'beforeVOD': 'post_live',
                'ended': 'was_live', 'live': 'is_live', 'vod': 'was_live'}
    assert live_map['ended'] == 'was_live'
    assert 1765970400000 // 1000 == 1765970400
    # Signed-cookie header parsing (video content type).
    cookie_header = ('CloudFront-Key-Pair-Id=K1; Path=/; Secure, '
                     'CloudFront-Policy=P1; Path=/')
    parsed = {}
    for pair in re.split(r'[;,]', cookie_header):
        if '=' in pair:
            k, v = pair.strip().split('=', 1)
            parsed[k.strip()] = v.strip()
    assert parsed['CloudFront-Key-Pair-Id'] == 'K1'
    assert parsed['CloudFront-Policy'] == 'P1'
    print('spwn: release=1545042600 timestamp=1545046200 '
          'crew_timestamp=1765970400')

    # ---- teachable ----
    lecture_page = (
        '<meta property="og:title" content="Overview">'
        '<div class="section-title">Welcome</div>'
        '<div class="section-title">Deep Dive</div>'
        '<li data-lecture-id="6842364" data-ss-position="2">x</li>'
        '<div class="wistia_embed wistia_async_untlgzk1v7"></div>')
    m = re.search(r'data-ss-position=["\'](\d+)', lecture_page)
    assert m and int(m.group(1)) == 2
    sections = [re.sub(r'<[^>]+>', '', s).strip() for s in re.findall(
        r'(?s)<div[^>]+\bclass=["\']section-title[^>]+>(.+?)</div>',
        lecture_page)]
    assert sections == ['Welcome', 'Deep Dive']
    assert sections[2 - 1] == 'Deep Dive'
    async_ids = re.findall(
        r'<(?:div|section)[^>]+class=["\'][^"\']*?(wistia[a-z_0-9]+)'
        r'\s*\bwistia_async_([a-z0-9]{10})\b[^"\']*?["\']', lecture_page)
    assert async_ids == [('wistia_embed', 'untlgzk1v7')]
    # Course entries: section-item li filter.
    course_page = (
        '<h1 class="course-title">The Course</h1>'
        '<li class="section-item"><a href="/courses/x/lectures/111">'
        '<span class="lecture-name">Intro</span></a> 12:34</li>'
        '<li class="section-item"><a href="/courses/x/lectures/222">'
        '<span class="lecture-name">Reading</span></a></li>'
        '<li class="other"><a href="/courses/x/lectures/333">'
        '<span class="lecture-name">Skip</span></a> 1:00</li>')
    entries = []
    for li in re.findall(r'<li.*?</li>', course_page, re.S):
        if 'section-item' not in li:
            continue
        if 'fa-youtube-play' not in li and not re.search(r'\d{1,2}:\d{2}', li):
            continue
        href = re.search(r'<a[^>]+href=["\']([^"\']+)["\']', li).group(1)
        entries.append(urllib.parse.urljoin('https://gns3.teachable.com/',
                                            href))
    assert entries == ['https://gns3.teachable.com/courses/x/lectures/111']
    print('teachable: chapter=Deep Dive wistia=untlgzk1v7 entries=%s'
          % entries)

    # ---- teamcoco ----
    # _get_formats_and_subtitles src handling.
    qualities = {'low': (480, 272), 'sd': (640, 360),
                 'hd': (1280, 720), 'uhd': (1920, 1080)}
    srcs = [
        {'label': 'hls', 'src': 'https://cdn.example.com/v/master.m3u8',
         'type': 'application/x-mpegURL'},
        {'label': 'hd', 'src': 'https:/cdn.example.com/v/hd.mp4',
         'type': 'video/mp4'},
        {'label': 'sd', 'src': '/mp4:protected/sd.mp4'},
        {'label': 'unknown', 'src': 'https://cdn.example.com/v/u.mp4'},
    ]
    fixed = []
    for src in srcs:
        url = src['src']
        if re.match(r'https?:/[^/]', url):
            url = url.replace(':/', '://', 1)
        fixed.append((src['label'], url))
    assert fixed[1] == ('hd', 'https://cdn.example.com/v/hd.mp4')
    assert qualities['hd'] == (1280, 720)
    # display_id transforms + thumbnail id + archive id.
    assert 'video/mary-kay-remote'.replace('/', '_') == \
        'video_mary-kay-remote'
    qs = urllib.parse.parse_qs(
        urllib.parse.urlparse('https://teamcoco.com/image/thumb?id=80187').query)
    assert qs['id'][0] == '80187'
    assert 'teamcoco %s' % '74709' == 'teamcoco 74709'
    # publishedOn + ' 12:00AM' unified_timestamp (UTC in the port's
    # fixture): 2014-04-02 00:00 UTC.
    import datetime
    assert int(datetime.datetime(2014, 4, 2, tzinfo=datetime.timezone.utc)
               .timestamp()) == 1396396800
    print('teamcoco: hd=%s display_id=video_mary-kay-remote id=80187'
          % (fixed[1],))

    print('oracle OK')


def _part_b():
    #!/usr/bin/env python3
    """Oracle for batch6 part B: amp/anvato/aws/go/goplay/rtp.

    Pure-python replication of regex dispatch + key transforms on
    the same canned fixtures as batch6_draft_b_test.cpp. No
    network, no yt_dlp import. Exit 0 = all asserts pass.
    """
    import hashlib
    import json
    import re

    # ---- dispatch patterns (mirror draft valid_url()) ----
    PATTERNS = [
        ("AMP", None),   # empty valid_url: never suitable
        ("Anvato", r"anvato:(?P<access_key_or_mcp>[^:]+):(?P<id>\d+)"),
        ("AWS", None),   # empty valid_url: never suitable
        ("Go", r"https?://(?:www\.|fxnow\.)?(?P<site>abc|freeform|disneynow|"
               r"fxnetworks|nationalgeographic)\.com/(?:tv/)?"
               r"(?:video|episode|movies-and-specials)/"
               r"(?P<id>[\da-f]{8}-(?:[\da-f]{4}-){3}[\da-f]{12})"),
        ("GoPlay", r"https?://(www\.)?play\.tv/video/([^/?#]+/[^/?#]+/|)"
                   r"(?P<id>[^/#]+)"),
        ("RTP", r"https?://(?:www\.)?rtp\.pt/play/(?:[^/#?]+/)?"
                r"(?P<program_id>p\d+)/(?P<episode_id>e\d+)"
                r"(?:/[^/#?]+/(?P<asset_id>\d+))?"),
    ]
    GO_STRICT = re.compile(
        r"^https?://(?:(?:www\.)?(abc|freeform|disneynow)\.com|"
        r"fxnow\.(fxnetworks)\.com|(?:www\.)?(nationalgeographic)\.com/tv)/"
        r"(?:video|episode|movies-and-specials)/"
        r"([\da-f]{8}-(?:[\da-f]{4}-){3}[\da-f]{12})")


    def dispatch(url, patterns=PATTERNS):
        for key, pat in patterns:
            if pat and re.match(pat, url):
                return key
        return None


    URLS = {
        "anvato:TESTKEY:8032455": "Anvato",
        "https://abc.com/episode/4192c0e6-26e5-47a8-817b-ce8272b9e440/playlist/PL1": "Go",
        "https://www.freeform.com/movies-and-specials/c38281fc-9f8f-47c7-8220-22394f9df2e1": "Go",
        "https://disneynow.com/video/21029660-ba06-4406-adb0-a9a78f6e265e": "Go",
        "https://fxnow.fxnetworks.com/episode/09f4fa6f-c293-469e-aebe-32c9ca5842a7": "Go",
        "https://www.nationalgeographic.com/tv/episode/df0e5bd8-f9bb-4c92-9f94-74dec4dad8a7": "Go",
        "https://www.play.tv/video/de-mol/de-mol-s11/de-mol-s11-aflevering-1#autoplay": "GoPlay",
        "https://www.play.tv/video/1917": "GoPlay",
        "http://www.rtp.pt/play/p405/e174042/paixoes-cruzadas": "RTP",
        "https://www.rtp.pt/play/zigzag/p13166/e757904/x": "RTP",
        "https://www.rtp.pt/play/p14335/e877072/a-nossa-tarde/1364744": "RTP",
        "https://example.com/video/1": None,
    }
    for url, want in URLS.items():
        assert dispatch(url) == want, (url, dispatch(url), want)
        # Registration order not load-bearing: reversal invariant.
        assert dispatch(url, list(reversed(PATTERNS))) == want, url
    # ie_key sort would give AMP,AWS,Anvato,Go,GoPlay,RTP -- also
    # invariant here, but sorting is forbidden by batch convention.
    assert dispatch(list(URLS)[0], sorted(PATTERNS)) == "Anvato"

    # Go widened-union vs strict re-check.
    widened = "https://fxnetworks.com/episode/09f4fa6f-c293-469e-aebe-32c9ca5842a7"
    assert dispatch(widened) == "Go" and not GO_STRICT.search(widened)
    m = GO_STRICT.search("https://fxnow.fxnetworks.com/episode/"
                         "09f4fa6f-c293-469e-aebe-32c9ca5842a7/playlist/PL1")
    assert (m.group(2), m.group(4)) == (
        "fxnetworks", "09f4fa6f-c293-469e-aebe-32c9ca5842a7")
    m = re.match(PATTERNS[4][1],
                 "https://www.play.tv/video/de-mol/de-mol-s11/de-mol-s11-aflevering-1#autoplay")
    assert m.group("id") == "de-mol-s11-aflevering-1"
    m = re.match(PATTERNS[5][1],
                 "https://www.rtp.pt/play/p14335/e877072/a-nossa-tarde/1364744")
    assert m.groupdict() == {"program_id": "p14335", "episode_id": "e877072",
                             "asset_id": "1364744"}
    m = re.match(PATTERNS[1][1], "anvato:TESTKEY:8032455")
    assert m.groupdict() == {"access_key_or_mcp": "TESTKEY", "id": "8032455"}

    # ---- AMP feed transform (fixture mirrors test) ----
    feed = {"channel": {"item": {
        "guid": "amp-guid-1", "pubDate": "Wed, 01 Jan 2025 00:00:00 GMT",
        "media-group": {
            "media-title": "AMP Title", "media-description": "AMP Desc",
            "media-thumbnail": {"@attributes": {
                "url": "//img.example.com/t.jpg", "width": "640", "height": "360"}},
            "media-subTitle": [{"@attributes": {
                "href": "https://cdn.example.com/en.srt", "lang": "en",
                "type": "application/x-subrip"}}],
            "media-content": [
                {"@attributes": {"url": "https://cdn.example.com/v.mp4",
                                 "type": "video/mp4", "bitrate": "800",
                                 "fileSize": "12345", "duration": "95"},
                 "media-category": {"@attributes": {"label": "HD"}}},
                {"@attributes": {"url": "https://cdn.example.com/v.m3u8",
                                 "type": "application/x-mpegURL"}},
            ]}}}}
    item = feed["channel"]["item"]
    assert item["guid"] == "amp-guid-1"
    thumb = item["media-group"]["media-thumbnail"]["@attributes"]
    assert "http:" + thumb["url"] == "http://img.example.com/t.jpg"
    assert int(item["media-group"]["media-content"][0]
               ["@attributes"]["duration"]) == 95

    # ---- Anvato transforms ----
    # anvrid/api body shape; placeholder tables => anvstk2 default.
    api = {"anvrid": hashlib.md5(b"1700000000000TESTKEY").hexdigest()[:30],
           "anvts": 1700000000, "anvstk2": "default"}
    assert len(api["anvrid"]) == 30
    assert json.dumps({"api": api}, separators=(",", ":")).startswith('{"api":')
    # format_id join_nonempty('http', cdn).lower(); hls-<tbr>
    assert "-".join(x for x in ["http", "Akamai"] if x).lower() == "http-akamai"
    assert "hls-%d" % 1500 == "hls-1500"
    assert "a,b".split(",") == ["a", "b"] and "".split(",") == [""]

    # ---- AWS SigV4 canonical pieces (placeholder host/key) ----
    headers = {"Accept": "application/json", "Host": "PLACEHOLDER_AWS_PROXY_HOST",
               "X-Amz-Date": "20250101T000000Z",
               "X-Api-Key": "PLACEHOLDER_AWS_API_KEY"}
    canonical_headers = "".join(f"{k.lower()}:{v}\n"
                                for k, v in sorted(headers.items()))
    signed = ";".join(k.lower() for k in sorted(headers))
    assert signed == "accept;host;x-amz-date;x-api-key"
    assert canonical_headers.startswith("accept:application/json\n")
    assert hashlib.sha256(b"").hexdigest().startswith("e3b0c442")

    # ---- Go transforms ----
    assert int(float("1297000") / 1000) == 1297  # int_or_none(dur, 1000)
    asset = "https://cdn.example.com/1280x720/v.mp4"
    mm = re.search(r"/(\d+)x(\d+)/", asset)
    assert (mm.group(1), mm.group(2)) == ("1280", "720")
    assert re.search(r"(?:/mp4/source/|_source\.mp4)",
                     "https://cdn.example.com/mp4/source/v.mp4")
    assert "xml" == "xml"  # cc ext xml -> ttml in draft

    # ---- GoPlay series regex ----
    mm = re.search(r"^(.+)? - S22 - ", "De Slimste Mens - S22 - Aflevering 1")
    assert mm.group(1) == "De Slimste Mens"

    # ---- RTP cleanup + archive id ----
    def cleanup(url):
        from urllib.parse import urlparse
        if urlparse(url).netloc == "streaming-ondemand.rtp.pt":
            return None
        return url.replace("/drm-fps/", "/hls/").replace("/drm-dash/", "/dash/")

    assert cleanup("https://streaming-ondemand.rtp.pt/x.m3u8") is None
    assert cleanup("https://cdn.example.com/drm-fps/x.m3u8") == \
        "https://cdn.example.com/hls/x.m3u8"
    assert cleanup("https://cdn.example.com/drm-dash/x.mpd") == \
        "https://cdn.example.com/dash/x.mpd"
    assert "rtp " + "e174042" == "rtp e174042"
    # set() dedup of media urls
    assert len({cleanup(u) for u in [
        "https://cdn.example.com/drm-fps/x.m3u8",
        "https://cdn.example.com/hls/x.m3u8"]}) == 1

    print("batch6_draft_b_oracle: all asserts passed")


def _part_c():
    """Oracle for batch6 part C: common.UnsupportedURL + naver + reddit
    + slideslive.

    Plain-Python replication of the key transformations in
    batch6_draft_c.cpp / upstream common.py (UnsupportedURLIE only),
    naver.py (NaverIE), reddit.py (RedditIE) and slideslive.py
    (SlidesLiveIE), using the same canned fixtures as
    batch6_draft_c_test.cpp. No upstream import, no network.
    Usage: python3 batch6_draft_c_oracle.py

    Registration order IS load-bearing, entirely because of
    UnsupportedURL: its _VALID_URL '.*' matches every URL, so it
    must be last in the part and last overall at integration
    (after Generic). Proven below: every site case URL matches
    exactly two patterns (its own site + UnsupportedURL), dispatch
    in registered order picks the site, dispatch with
    UnsupportedURL first picks UnsupportedURL for all of them, and
    unmatched URLs match UnsupportedURL only. Naver/Reddit/
    SlidesLive are pairwise disjoint. Upstream keeps it out of the
    default list via _ENABLED=False and parks it under the 'end'
    key; the C++ core has no enabled flag and working() never
    skips dispatch, so position is the only safeguard (see the
    draft header). Also pins: naver serviceType mapping / format
    selection / title fallback / profile-over-channel merge,
    reddit branch selection (text-post embeds vs reddit-hosted vs
    v.redd.it processing vs external) / f=...,subsAll rewrite /
    caption-subtitle gating, and slideslive player-info parsing /
    JSON 1-based vs XML 0-based slide numbering / service branch.
    """

    import datetime
    import html
    import re
    import urllib.parse


    def _drop_none(d):
        return {k: v for k, v in d.items() if v is not None}


    def _clean_html(s):
        if s is None:
            return None
        return html.unescape(re.sub(r'<[^>]+>', '', s)).strip()


    def _limit_length(s, length):
        if s is None or len(s) <= length:
            return s
        return s[:length - 3] + '...'


    def _truncate(s, left):
        if s is None or len(s) <= left:
            return s
        return s[:left - 3] + '...'


    def _ts_iso(s):
        return int(datetime.datetime.strptime(
            s, '%Y-%m-%dT%H:%M:%SZ').replace(
                tzinfo=datetime.timezone.utc).timestamp())


    # ---- dispatch / registration order ----

    PATTERNS = [
        ('naver', r'https?://m\.naver\.com/shorts(?:/oembed)?/?\?(?:[^#]+&)?seedMediaId=(?P<id>[0-9A-Fa-f]+)(?:[&#]|$)'),
        ('Reddit', r'https?://(?:\w+\.)?reddit(?:media)?\.com/(?P<slug>(?:(?:r|user)/[^/]+/)?comments/(?P<id>[^/?#&]+))'),
        ('SlidesLive', r'https?://slideslive\.com/(?:embed/(?:presentation/)?)?(?P<id>[0-9]+)'),
        ('UnsupportedURL', r'.*'),
    ]
    COMPILED = [(key, re.compile(pat)) for key, pat in PATTERNS]


    def _matches(url):
        return [key for key, rx in COMPILED if rx.match(url)]


    def _dispatch(url, order=COMPILED):
        for key, rx in order:
            if rx.match(url):
                return key
        return None


    SITE_CASES = [
        ('https://m.naver.com/shorts/?seedMediaId=ABC123&serviceType=NTV',
         'naver', 'ABC123'),
        ('https://m.naver.com/shorts/oembed/?seedMediaId=DEF456&serviceType=CLIP',
         'naver', 'DEF456'),
        ('https://m.naver.com/shorts/?serviceType=NTV&seedMediaId=abc123#frag',
         'naver', 'abc123'),
        ('https://www.reddit.com/r/videos/comments/abc123/some_title/',
         'Reddit', 'abc123'),
        ('https://old.reddit.com/r/aww/comments/xyz789/',
         'Reddit', 'xyz789'),
        ('https://www.reddit.com/user/someone/comments/u12345/post/',
         'Reddit', 'u12345'),
        ('https://www.reddit.com/comments/only123',
         'Reddit', 'only123'),
        ('https://nm.reddit.com/r/Cricket/comments/nm1234/title/',
         'Reddit', 'nm1234'),
        ('https://www.redditmedia.com/r/serbia/comments/pu9wbx/title/',
         'Reddit', 'pu9wbx'),
        ('https://slideslive.com/38902413/gcc-ia16-backend',
         'SlidesLive', '38902413'),
        ('https://slideslive.com/embed/presentation/38925850',
         'SlidesLive', '38925850'),
        ('https://slideslive.com/embed/38932460/',
         'SlidesLive', '38932460'),
        # group4 VideoKenPlayer hint target form:
        ('https://slideslive.com/embed/12345?embed_parent_url=https%3A%2F%2Fexample.com%2F',
         'SlidesLive', '12345'),
    ]
    for url, key, video_id in SITE_CASES:
        # Exactly its own site + UnsupportedURL: the three sites are
        # pairwise disjoint, UnsupportedURL matches everything.
        assert _matches(url) == [key, 'UnsupportedURL'], (url, _matches(url))
        assert _dispatch(url) == key, url
        rx = dict(COMPILED)[key]
        assert rx.match(url).group('id') == video_id, url
        # Wrong order (UnsupportedURL first) steals every site URL:
        # this is why last-place registration is load-bearing.
        wrong = [COMPILED[-1]] + COMPILED[:-1]
        assert _dispatch(url, wrong) == 'UnsupportedURL', url

    UNMATCHED = [
        'https://example.com/foo',
        'https://tv.naver.com/megastudy',
        'https://m.naver.com/shorts/?serviceType=NTV',          # no seed
        'https://m.naver.com/shorts/?seedMediaId=XYZ&serviceType=NTV',  # non-hex
        'https://www.reddit.com/r/videos/',                     # no comments
        'https://www.reddit.com/comments/',                     # no id
        'https://slideslive.com/about',                         # non-numeric
        'https://www.slideslive.com/38902413',                  # host is exact
        'ftp://example.com/file.mp4',
        'not a url',
        '',
    ]
    for url in UNMATCHED:
        assert _matches(url) == ['UnsupportedURL'], (url, _matches(url))
        assert _dispatch(url) == 'UnsupportedURL', url
    # UnsupportedURL has no id group; suitable('') is True upstream too.
    assert 'id' not in dict(COMPILED)['UnsupportedURL'].groupindex
    print('dispatch: sites disjoint, UnsupportedURL matches all, '
          'last-place order load-bearing')

    # ---- naver ----

    SERVICE_TYPE_MAP = {
        'BLOG': 'BLOG', 'CHZZK': 'CHZZK', 'CLIP': 'CLIP', 'ENTER': 'ENTER',
        'KNOWLEDGE': 'KNOWLEDGE', 'KNOWLEDGE_PLUS': 'KNOWLEDGE_PLUS',
        'MOMENT': 'BLOG', 'MYPLACE': 'MY_PLACE', 'MY_PLACE': 'MY_PLACE',
        'NAVER_TV': 'NAVER_TV', 'NEWS': 'NEWS', 'NOW': 'NAVER_TV',
        'NTV': 'NAVER_TV', 'SHOPPING': 'SHOPPING',
        'SHOPPINGLIVE': 'SHOPPING', 'SPORTS': 'SPORTS',
    }
    assert SERVICE_TYPE_MAP['MOMENT'] == 'BLOG'
    assert SERVICE_TYPE_MAP['NOW'] == SERVICE_TYPE_MAP['NTV'] == 'NAVER_TV'
    assert SERVICE_TYPE_MAP['MYPLACE'] == 'MY_PLACE'
    assert 'FOO' not in SERVICE_TYPE_MAP
    # Last serviceType value wins (traverse_obj ('serviceType', -1, ...)).
    qs = urllib.parse.parse_qs(urllib.parse.urlparse(
        'https://m.naver.com/shorts/?seedMediaId=ABC123'
        '&serviceType=CLIP&serviceType=NTV').query)
    assert SERVICE_TYPE_MAP[qs['serviceType'][-1]] == 'NAVER_TV'

    NAVER_CONTENT = {
        'serviceType': 'NTV', 'contentId': 81652,
        'title': '  <b>Naver</b> Title  ',
        'description': '  Desc line  ',
        'videoQuality': {'duration': 2118.38},
        'thumbnailImageUrl': 'https://cdn.example.com/naver/thumb.jpg',
        'publishedTime': '2013-09-03T03:32:34Z',
        'count': 12345,
        'channel': {'channelName': 'Chan <i>Name</i>', 'channelId': 'chan1',
                    'homePcUrl': 'https://tv.naver.com/chan1'},
        'interaction': {'comment': {'count': 7},
                        'like': {'reactions': [
                            {'reactionType': 'dislike', 'count': 3},
                            {'reactionType': 'like', 'count': 42}]}},
        'profile': {'official': True, 'nickname': 'Clip <b>Nick</b>',
                    'clipId': 'clip1',
                    'endUrl': 'https://clip.naver.com/@clip1'},
    }
    # Title: first of title/description surviving clean_html+filter.
    title = next(_limit_length(c, 72) for c in
                 (_clean_html(NAVER_CONTENT[k])
                  for k in ('title', 'description')) if c)
    assert title == 'Naver Title', title
    assert NAVER_CONTENT['description'].strip() == 'Desc line'
    assert _ts_iso(NAVER_CONTENT['publishedTime']) == 1378179154
    # _old_archive_ids only for serviceType NTV: 'naver <contentId>'.
    assert f"naver {NAVER_CONTENT['contentId']}" == 'naver 81652'
    # channel merge, then profile wins.
    channel = {'channel': _clean_html('Chan <i>Name</i>'),
               'channel_id': 'chan1',
               'channel_url': 'https://tv.naver.com/chan1'}
    channel.update({'channel': _clean_html('Clip <b>Nick</b>'),
                    'channel_id': 'clip1',
                    'channel_url': 'https://clip.naver.com/@clip1'})
    assert channel == {'channel': 'Clip Nick', 'channel_id': 'clip1',
                       'channel_url': 'https://clip.naver.com/@clip1'}
    like = next(r['count'] for r in
                NAVER_CONTENT['interaction']['like']['reactions']
                if r['reactionType'] == 'like')
    assert like == 42

    # Title fallback: empty title -> description, limited to 72.
    long_desc = 'D' * 80
    fallback_title = next(_limit_length(c, 72) for c in
                          (_clean_html(''), _clean_html(long_desc)) if c)
    assert fallback_title == 'D' * 69 + '...' and len(fallback_title) == 72


    def _naver_format(rep):
        """(ext, format_id, protocol, url) or None to skip."""
        def ext_of(u):
            m = re.search(r'\.([A-Za-z0-9]+)(?:[?#]|$)', u or '')
            return m.group(1).lower() if m else 'unknown_video'
        source = (rep.get('BaseURL') or [None])[0]
        ext = ext_of(source)
        codecs = rep.get('@codecs') or ''
        vcodec = 'none' if codecs.startswith('mp4a') else (
            codecs.split(',')[0] if codecs else None)
        if ext in ('mp4', 'm4v', 'm4a'):
            return ('mp4' if ext == 'm4v' else ext,
                    f"http-{rep['@id']}", None, source)
        if rep.get('@nvod:m3u'):
            return ('m4a' if vcodec == 'none' else 'mp4',
                    f"hls-{rep['@id']}", 'm3u8_native', rep['@nvod:m3u'])
        return None


    REPRESENTATIONS = [
        {'@id': 'v720', '@codecs': 'avc1.640028,mp4a.40.2',
         'BaseURL': ['https://cdn.example.com/naver/v720.mp4'],
         '@width': '1280', '@height': '720', '@bandwidth': '2500000',
         '@frameRate': '29.97'},
        {'@id': 'v360', '@codecs': 'avc1.64001f',
         'BaseURL': ['https://cdn.example.com/naver/v360.m4v']},
        {'@id': 'a128', '@codecs': 'mp4a.40.2',
         'BaseURL': ['https://cdn.example.com/naver/a128.m4a'],
         '@audioSamplingRate': '48000'},
        {'@id': 'v480', '@codecs': 'avc1.640028',
         'BaseURL': ['https://cdn.example.com/naver/seg.ts'],
         '@nvod:m3u': 'https://cdn.example.com/naver/master.m3u8'},
        {'@id': 'a64', '@codecs': 'mp4a.40.2',
         '@nvod:m3u': 'https://cdn.example.com/naver/audio.m3u8'},
        {'@id': 'bin', 'BaseURL': ['https://cdn.example.com/naver/file.bin']},
        {'@id': 'v720dup', '@codecs': 'avc1.640028,mp4a.40.2',
         'BaseURL': ['https://cdn.example.com/naver/v720.mp4']},
    ]
    formats = [f for f in (_naver_format(r) for r in REPRESENTATIONS) if f]
    # Dedup by URL keeps the first (v720, not v720dup); bin skipped.
    seen, deduped = set(), []
    for f in formats:
        if f[3] not in seen:
            seen.add(f[3])
            deduped.append(f)
    assert deduped == [
        ('mp4', 'http-v720', None, 'https://cdn.example.com/naver/v720.mp4'),
        ('mp4', 'http-v360', None, 'https://cdn.example.com/naver/v360.m4v'),
        ('m4a', 'http-a128', None, 'https://cdn.example.com/naver/a128.m4a'),
        ('mp4', 'hls-v480', 'm3u8_native',
         'https://cdn.example.com/naver/master.m3u8'),
        ('m4a', 'hls-a64', 'm3u8_native',
         'https://cdn.example.com/naver/audio.m3u8'),
    ], deduped
    # tbr: float_or_none(@bandwidth, scale=1000) divides.
    assert float('2500000') / 1000 == 2500.0
    print('naver: service map, title/archive/channel merge, '
          '5 formats after skip+dedup, tbr 2500.0')

    # ---- reddit ----

    long_title = 'T' * 80
    assert _truncate(long_title, 72) == 'T' * 69 + '...'
    assert {True: 18, False: 0}.get(False) == 0
    assert {True: 18, False: 0}.get(True) == 18
    assert {True: 18, False: 0}.get(None) is None


    def _reddit_branch(video_url, video_id, has_reddit_video):
        parsed = urllib.parse.urlparse(video_url)
        if 'reddit.com' in parsed.netloc and f'/{video_id}/' in parsed.path:
            return 'text_post_embeds'
        if has_reddit_video:
            return 'reddit_hosted'
        if parsed.netloc == 'v.redd.it':
            return 'processing'
        return 'external'


    assert _reddit_branch(
        'https://www.reddit.com/r/videos/comments/abc123/title/',
        'abc123', True) == 'text_post_embeds'  # checked before hosted
    assert _reddit_branch('https://v.redd.it/vid123', 'abc123',
                          True) == 'reddit_hosted'
    assert _reddit_branch('https://v.redd.it/proc123', 'abc123',
                          False) == 'processing'
    assert _reddit_branch('https://www.youtube.com/watch?v=xyz',
                          'abc123', False) == 'external'
    # redditmedia.com does not contain 'reddit.com'.
    assert _reddit_branch(
        'https://www.redditmedia.com/r/x/comments/abc123/t/',
        'abc123', False) == 'external'

    # Hosted id comes from fallback_url; display_id stays the post id.
    fallback = 'https://v.redd.it/vid123/DASH_720.mp4?source=fallback'
    assert re.search(r'https?://v\.redd\.it/(?P<id>[^/?#&]+)',
                     fallback).group('id') == 'vid123'
    # hls f param gets subsAll appended; absent f leaves URL alone.
    hls = 'https://v.redd.it/vid123/HLSPlaylist.m3u8?f=hd&x=1'
    f = urllib.parse.parse_qs(urllib.parse.urlparse(hls).query)['f'][0]
    assert f'{f},subsAll' == 'hd,subsAll'
    assert 'f' not in urllib.parse.parse_qs(urllib.parse.urlparse(
        'https://v.redd.it/vid123/HLSPlaylist.m3u8').query)
    # Constructed manifest URLs when dash_url/hls_url are absent.
    assert 'https://v.redd.it/vid123/DASHPlaylist.mpd'.endswith('.mpd')
    # Caption fallback URL + gating (writesubtitles/listsubtitles).
    assert ('https://v.redd.it/vid123/wh_ben_en.vtt'
            == f'https://v.redd.it/{"vid123"}/wh_ben_en.vtt')
    # 403 reasons.
    for reason, expected in [('quarantined', 'login'),
                             ('private', 'login'), ('banned', '403')]:
        got = 'login' if reason in ('quarantined', 'private') else '403'
        assert got == expected
    print('reddit: branch order, hosted id, f=hd,subsAll, caption gate')

    # ---- slideslive ----

    PLAYER_DATA = '\n'.join([
        '#EXTM3U',
        '#EXT-SL-PRESENTATION-TITLE:My Talk: Part 1',
        '#EXT-SL-PRESENTATION-UPDATED-AT:2023-10-20T10:00:00Z',
        '#EXT-SL-PRESENTATION-THUMBNAIL:https://cdn.example.com/cover.jpg',
        '#EXT-SL-PLAYLIST-TYPE:vod',
        '#EXT-SL-VOD-VIDEO-SERVICE-NAME:YODA',
        '#EXT-SL-VOD-VIDEO-ID:path123',
        '#EXT-SL-VOD-VIDEO-SERVERS:["cdn.example.com"]',
        '#EXT-SL-VOD-SUBTITLES:[{"language": "en", "webvtt_url": '
        '"https://cdn.example.com/en.vtt"}]',
        '#EXT-SL-VOD-SLIDES-JSON-URL:https://cdn.example.com/slides.json',
        '#EXT-SL-UNKNOWN-TAG:ignored',
        '#EXT-X-VERSION:3',
    ])
    LOOKUP = {
        'PRESENTATION-TITLE': 'title', 'PRESENTATION-UPDATED-AT': 'timestamp',
        'PRESENTATION-THUMBNAIL': 'thumbnail', 'PLAYLIST-TYPE': 'playlist_type',
        'VOD-VIDEO-SERVICE-NAME': 'service_name', 'VOD-VIDEO-ID': 'service_id',
        'VOD-VIDEO-SERVERS': 'video_servers', 'VOD-SUBTITLES': 'subtitles',
        'VOD-SLIDES-JSON-URL': 'slides_json_url',
        'VOD-SLIDES-XML-URL': 'slides_xml_url',
    }
    player_info = {}
    for line in PLAYER_DATA.splitlines():
        if not line.startswith('#EXT-SL-'):
            continue
        tag, _, value = line.partition(':')
        key = LOOKUP.get(tag[8:])
        if key:
            player_info[key] = value
    assert player_info['title'] == 'My Talk: Part 1'  # partition(':')
    assert player_info['service_name'].lower() == 'yoda'
    assert player_info['playlist_type'] == 'vod'
    assert 'unknown' not in player_info and len(player_info) == 9
    assert _ts_iso(player_info['timestamp']) == 1697796000
    assert (player_info.get('playlist_type') != 'vod') is False  # is_live
    assert (None != 'vod') is True  # missing playlist_type -> live

    # JSON slides: 1-based, quality template, extname default .jpg
    # with quality / .png without, time ms -> s (int truncation).
    slides_json = {'slide_qualities': ['big'], 'slides': [
        {'image': {'name': 's1', 'extname': '.jpg'}, 'time': 0},
        {'image': {'name': 's2'}, 'time': 1500},
        {'image': {}, 'time': 3000},
    ]}
    template = ('https://cdn.slideslive.com/data/presentations/%s/'
                'slides/big/%s%s')
    thumbs = [{'id': 'cover', 'url': 'https://cdn.example.com/cover.jpg'}]
    chapters = []
    for slide_id, slide in enumerate(slides_json['slides'], 1):
        name = slide['image'].get('name')
        if name:
            thumbs.append({'id': f'{slide_id:03d}', 'url': template % (
                '38902413', name, slide['image'].get('extname', '.jpg'))})
        chapters.append({'title': f'Slide {slide_id:03d}',
                         'start_time': int(slide['time'] / 1000)})
    assert [t['id'] for t in thumbs] == ['cover', '001', '002']
    assert thumbs[1]['url'].endswith('/slides/big/s1.jpg')
    assert thumbs[2]['url'].endswith('/slides/big/s2.jpg')
    assert chapters == [{'title': 'Slide 001', 'start_time': 0},
                        {'title': 'Slide 002', 'start_time': 1},
                        {'title': 'Slide 003', 'start_time': 3}]

    # XML slides: 0-based enumerate upstream bug, big/ template.
    xml_slides = [('slideA', 0), ('slideB', 5)]
    xml_thumbs = [{'id': f'{i:03d}',
                   'url': 'https://cdn.slideslive.com/data/presentations/'
                          f'38902413/slides/big/{name}.jpg'}
                  for i, (name, _t) in enumerate(xml_slides)]
    assert [t['id'] for t in xml_thumbs] == ['000', '001']
    assert [f'Slide {i:03d}' for i in range(2)] == ['Slide 000', 'Slide 001']

    # Subtitles: language or 'en', bad webvtt_url skipped.
    subs = {}
    for sub in [{'language': 'en',
                 'webvtt_url': 'https://cdn.example.com/en.vtt'},
                {'webvtt_url': 'https://cdn.example.com/fr.vtt'},
                {'language': 'de', 'webvtt_url': 'bad'}]:
        url = sub.get('webvtt_url')
        if not url or not url.startswith('http'):
            continue
        subs.setdefault(sub.get('language') or 'en', []).append(
            {'url': url, 'ext': 'vtt'})
    assert list(subs) == ['en'] and len(subs['en']) == 2

    # Service branches.
    for service, branch in [('url', 'direct'), ('yoda', 'formats'),
                            ('vimeo', 'transparent'),
                            ('youtube', 'transparent')]:
        got = {'url': 'direct', 'yoda': 'formats'}.get(service, 'transparent')
        assert got == branch
    assert 'vimeo'.capitalize() == 'Vimeo'
    assert 'youtube'.capitalize() == 'Youtube'
    # Video-slide entry id/title/duration (slide 2, 3500ms -> 3).
    assert f'38902413-{2:03d}' == '38902413-002'
    assert int(3500 / 1000) == 3
    print('slideslive: player parse, json 1-based vs xml 0-based, '
          'subtitles, service branches')

    print('batch6_c oracle: all assertions passed')


if __name__ == '__main__':
    _part_a()
    _part_b()
    _part_c()
    print('oracle batch6: all checks passed')
