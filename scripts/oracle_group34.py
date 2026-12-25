"""Oracle for group34 (nrk + rai) of ytdlp.cpp.

Plain-Python replication of key transformations, same canned fixtures
as tests/test_extractors_group34.cpp. No upstream import, no network.
Each part runs in its own function scope (helper names collide).
Usage: python3 scripts/oracle_group34.py
"""

def _oracle_nrk():
    """Oracle fragment for group34 NRK portion of ytdlp.cpp.

    Plain-Python replication of the key transformations in
    group34_draft_nrk.cpp / upstream nrk.py (NRKIE, NRKTVIE,
    NRKTVEpisodeIE, NRKTVSeasonIE, NRKTVSeriesIE, NRKTVDirekteIE,
    NRKRadioPodkastIE, NRKPlaylistIE, NRKTVEpisodesIE, NRKSkoleIE),
    using the same canned fixtures as group34_draft_nrk_test.cpp.
    No upstream import (standalone replication), no network.

    Usage: python3 group34_draft_nrk_oracle.py
    Prints the expected values the C++ tests assert, and self-checks
    the registration-order claims (suitable() is not virtual in C++).
    """
    import json
    import re
    from datetime import datetime

    # ---- fixtures (shared with the C++ test fragment) ----

    MANIFEST_SERIES = {
        'id': 'MDDP12000117', 'playability': 'playable',
        'availability': {'onDemand': {'from': '2017-06-27T12:30:22+02:00'}},
        'playable': {
            'duration': 2223.44,
            'assets': [
                {'format': 'hls', 'encrypted': True,
                 'url': 'https://cdn.example.com/secret.m3u8'},
                {'format': 'HLS',
                 'url': 'https://cdn.example.com/master.m3u8?bw_high=8000&adap=large'},
                {'format': 'mp3', 'url': 'https://cdn.example.com/audio.mp3'},
                'junk',
                {'format': 'hls', 'url': ''},
                {'url': 'https://cdn.example.com/only.m3u8'},
            ],
            'subtitles': [
                {'language': 'nb', 'type': 'nor',
                 'webVtt': 'https://cdn.example.com/nb-nor.vtt'},
                {'language': 'nb', 'type': 'ttv',
                 'webVtt': 'https://cdn.example.com/nb-ttv.vtt'},
                {'webVtt': 'https://cdn.example.com/default.vtt'},
                {'language': 'nn'},
            ],
        },
    }
    METADATA_SERIES = {
        'duration': '37:03',
        'preplay': {
            'titles': {'title': 'Alarm Trolltunga',
                       'subtitle': 'Trolltunga subtitle'},
            'description': 'Sesong 2\r\nLine2',
            'poster': {'images': [
                {'url': 'https://gfx.nrk.no/poster.jpg',
                 'pixelWidth': 1280, 'pixelHeight': 720},
                {'url': 'https://gfx.nrk.no/poster2.jpg'},
                {'url': ''},
            ]},
        },
        'legalAge': {'body': {'rating': {'code': '6'}}},
        '_links': {'series': {'name': 'series'}},
    }
    PROGRAMS_SERIES = {'seriesTitle': 'Alarm', 'seasonId': '126936',
                       'episodeTitle': '3. Trolltunga'}

    MANIFEST_CLIP = {
        'playability': 'playable',
        'availability': {'onDemand': {'from': '2014-03-25T00:00:00+01:00'}},
        'playable': {
            'duration': '4:22',
            'assets': [
                {'format': 'hls',
                 'url': 'https://foo.akamaihd.net/i/clip/master.m3u8?adap=small'},
                {'format': 'hls',
                 'url': 'https://nrk-od-no.telenorcdn.net/od/clip2.m3u8'},
            ],
        },
    }
    METADATA_CLIP = {
        'preplay': {
            'titles': {'title': 'Dompap og andre fugler i Piip-Show'},
            'description': 'Clip description',
            'poster': {'images': [
                {'url': 'https://gfx.nrk.no/clip.jpg',
                 'pixelWidth': 640, 'pixelHeight': 360}]},
        },
        'legalAge': {'body': {'rating': {'code': 'A'}}},
    }

    SEASON_PAGE1 = {
        'titles': {'title': 'Sesong 1'},
        '_embedded': {'episodes': {
            '_embedded': {'episodes': [
                {'prfId': 'MSUI14000116'}, {'episodeId': 'MSUI14000216'},
                {'prfId': ''}, {}]},
            '_links': {'next': {
                'href': 'tv/catalog/series/backstage/seasons/1?page=2'}}}},
    }
    SEASON_PAGE2 = {'_embedded': {'episodes': [{'prfId': 'MSUI14000316'}]}}

    SERIES_TV = {
        'titles': {'title': 'Backstage', 'subtitle': 'Backstage sub'},
        '_links': {'seasons': [
            {'href': 'https://tv.nrk.no/serie/backstage/sesong/1',
             'title': 'Sesong 1'},
            {'name': '2', 'title': 'Sesong 2'}]},
        '_embedded': {
            'instalments': [{'prfId': 'MSUI14000016'}],
            'seasons': [{'episodes': [{'prfId': 'MSUI19999916'}]}],
            'extraMaterial': {'episodes': [{'prfId': 'MSUI18888816'}]}},
    }
    SERIES_RADIO = {
        'seriesType': 'series',
        'series': {'titles': {'title': 'Dickie Dick Dickens',
                              'subtitle': 'Radio'}},
        '_embedded': {'seasons': [
            {'episodes': [{'prfId': 'DI11111111'}, {'prfId': 'DI22222222'}]},
            {'_embedded': {'episodes': [{'prfId': 'DI33333333'}]}}]},
    }

    PLAYLIST_PAGE = (
        '<html><head>'
        '<meta property="og:title" '
        'content="Gjenopplev den historiske solformørkelsen">'
        '<meta property="og:description" content="Solformørkelse beskrivelse">'
        '</head><body>'
        '<div class="rich" data-video-id="150533"></div>'
        '<a class="foo rich bar" href="#" '
        'data-video-id="ecc1b952-96dc-4a98-81b9-5296dc7a98d9"></a>'
        '<div class="plain" data-video-id="ignored"></div>'
        '</body></html>')
    EPISODES_PAGE = (
        '<html><body><h1>Nytt på nytt, sesong: 201210</h1>'
        '<div data-episode="MUHH46000117"></div>'
        "<div data-episode='MUHH46000217'></div>"
        '<div data-episode="short"></div></body></html>')

    # ---- replicated upstream helpers (standalone) ----

    CDN_REPL_REGEX = (
        r'://(?:nrkod\d{1,2}-httpcache0-47115-cacheod0\.dna\.ip-only\.net'
        r'/47115-cacheod0|nrk-od-no\.telenorcdn\.net'
        r'|minicdn-od\.nrk\.no/od/nrkhd-osl-rr\.netwerk\.no/no)/')


    def drop_none(d):
        return {k: v for k, v in d.items() if v is not None}


    def url_or_none(url):
        return url if isinstance(url, str) and re.match(r'https?://', url) else None


    def determine_ext(url):
        m = re.search(r'\.([A-Za-z0-9]+)(?:[?#]|$)', url or '')
        return m.group(1).lower() if m else 'unknown_video'


    def parse_duration(v):
        if isinstance(v, (int, float)):
            return float(v)
        if not isinstance(v, str):
            return None
        parts = v.split(':')
        try:
            nums = [float(p) for p in parts]
        except ValueError:
            return None
        total = 0.0
        for n in nums:
            total = total * 60 + n
        return total


    def parse_iso8601(s):
        return int(datetime.fromisoformat(s).timestamp()) if s else None


    def clean_asset_url(asset_url):
        """_extract_nrk_formats URL rewriting (adap removed, s=0,
        bw_*/no_audio_only stripped), before the m3u8 fetch."""
        from urllib.parse import parse_qsl, urlencode, urlsplit, urlunsplit
        parts = urlsplit(asset_url)
        query = [(k, v) for k, v in parse_qsl(parts.query) if k != 'adap']
        query = [(k, v) for k, v in query if k != 's'] + [('s', '0')]
        asset_url = urlunsplit(parts._replace(query=urlencode(query)))
        if re.match(r'https?://[^/]+\.akamaihd\.net/i/', asset_url):
            return ('akamai', asset_url)
        asset_url = re.sub(r'(?:bw_(?:low|high)=\d+|no_audio_only)&?', '',
                           asset_url)
        return ('m3u8', asset_url)


    def cdn_replaced(asset_url):
        # C++ deviation: fixed nrk-od-00 instead of random %02d.
        return re.sub(CDN_REPL_REGEX, '://nrk-od-00.akamaized.net/no/',
                      asset_url)


    def nrk_info(video_id, manifest, data, programs=None):
        """NRKIE._real_extract minus manifest fetching: formats are
        summarised as (kind, cleaned_url) / mp3 dicts, since the C++
        test serves canned m3u8 variants (master=2, only/single=1)."""
        video_id = manifest.get('id') or video_id
        playable = manifest['playable']
        formats = []
        for asset in playable['assets']:
            if not isinstance(asset, dict) or asset.get('encrypted'):
                continue
            format_url = url_or_none(asset.get('url'))
            if not format_url:
                continue
            asset_format = (asset.get('format') or '').lower()
            if asset_format == 'hls' or determine_ext(format_url) == 'm3u8':
                formats.append(clean_asset_url(format_url))
            elif asset_format == 'mp3':
                formats.append({'url': format_url, 'format_id': 'mp3',
                                'vcodec': 'none'})
        preplay = data['preplay']
        title = preplay['titles']['title']
        alt_title = preplay['titles'].get('subtitle')
        description = preplay.get('description', '').replace('\r', '\n') or None
        duration = (parse_duration(playable.get('duration'))
                    or parse_duration(data.get('duration')))
        thumbnails = [drop_none({
            'url': url_or_none(img.get('url')),
            'width': img.get('pixelWidth'), 'height': img.get('pixelHeight')})
            for img in preplay['poster']['images']
            if isinstance(img, dict) and url_or_none(img.get('url'))]
        subtitles = {}
        for sub in playable.get('subtitles') or []:
            if not isinstance(sub, dict) or not url_or_none(sub.get('webVtt')):
                continue
            key = sub.get('language') or 'nb'
            if sub.get('type'):
                key += '-' + sub['type']
            subtitles.setdefault(key, []).append({'url': sub['webVtt']})
        legal_age = (((data.get('legalAge') or {}).get('body') or {})
                     .get('rating') or {}).get('code')
        age_limit = 0 if legal_age == 'A' else (
            int(legal_age) if legal_age and legal_age.isdigit() else None)
        info = drop_none({
            'id': video_id, 'title': title, 'alt_title': alt_title,
            'description': description, 'duration': duration,
            'thumbnails': thumbnails, 'age_limit': age_limit,
            'formats': formats, 'subtitles': subtitles,
            'timestamp': parse_iso8601(
                manifest['availability']['onDemand']['from']),
        })
        is_series = ((data.get('_links') or {}).get('series') or {}).get(
            'name') == 'series'
        if is_series:
            programs = programs or {}
            series = programs.get('seriesTitle')
            season_id = programs.get('seasonId')
            season_number = programs.get('seasonNumber')
            episode = programs.get('episodeTitle')
            episode_number = programs.get('episodeNumber')
            if not series:
                series = title
            if alt_title:
                title += f' - {alt_title}'
            if not season_number:
                m = re.search(r'Sesong\s+(\d+)', description or '')
                season_number = int(m.group(1)) if m else None
            if not episode:
                episode = alt_title
            if not episode_number:
                m = re.search(r'^(\d+)\.', episode or '')
                episode_number = int(m.group(1)) if m else None
            if not episode_number:
                m = re.search(r'\((\d+)\s*:\s*\d+\)', description or '')
                episode_number = int(m.group(1)) if m else None
            info.update(drop_none({
                'title': title, 'series': series, 'season_id': season_id,
                'season_number': season_number, 'episode': episode,
                'episode_number': episode_number}))
        return info


    def raise_error(data):
        messages = {
            'ProgramRightsAreNotReady':
                'Du kan dessverre ikke se eller høre programmet',
            'ProgramRightsHasExpired': 'Programmet har gått ut',
            'NoProgramRights': 'Ikke tilgjengelig',
            'ProgramIsGeoBlocked':
                'NRK har ikke rettigheter til å vise dette programmet '
                'utenfor Norge',
        }
        message_type = data.get('messageType', '')
        if ('IsGeoBlocked' in message_type
                or (data.get('usageRights') or {}).get('isGeoBlocked') is True):
            return ('GeoRestrictedError', messages['ProgramIsGeoBlocked'], ['NO'])
        message = data.get('endUserMessage') or messages.get(
            message_type, message_type)
        return ('ExtractorError', f'NRK said: {message}', True)


    # ---- serie/season entries (eager pagination) ----

    def extract_entries(entry_list):
        entries = []
        for episode in entry_list or []:
            nrk_id = episode.get('prfId') or episode.get('episodeId')
            if nrk_id and isinstance(nrk_id, str):
                entries.append({'_type': 'url', 'url': f'nrk:{nrk_id}',
                                'ie_key': 'NRK', 'id': nrk_id})
        return entries


    def entries(pages):
        """_entries over a {href: data} page map, starting at pages[None]."""
        out, data, seen = [], pages[None], set()
        while True:
            embedded = data.get('_embedded') or data
            if not isinstance(embedded, dict):
                break
            assets_key = next((k for k in ('episodes', 'instalments')
                              if embedded.get(k)), None)
            if not assets_key:
                break
            assets = embedded.get(assets_key)
            lst = (((assets.get('_embedded') or {}).get(assets_key))
                   if isinstance(assets, dict) else None)
            if not isinstance(lst, list):
                lst = embedded.get(assets_key)
            out += extract_entries(lst if isinstance(lst, list) else [])
            next_href = ((data.get('_links') or {}).get('next') or {}).get('href')
            if not next_href:
                assets = (data.get('_embedded') or {}).get(assets_key)
                if isinstance(assets, dict):
                    next_href = ((assets.get('_links') or {}).get('next')
                                 or {}).get('href')
            if not next_href or next_href in seen:
                break
            seen.add(next_href)
            data = pages.get(next_href)
            if not data:
                break
        return out


    def series_entries(series, url, domain):
        out = entries({None: series})
        embedded = series.get('_embedded') or {}
        linked = (series.get('_links') or {}).get('seasons') or []
        embedded_seasons = embedded.get('seasons') or []
        if len(linked) > len(embedded_seasons):
            from urllib.parse import urljoin
            for season in linked:
                season_url = urljoin(url, season.get('href')) \
                    if season.get('href') else None
                if not season_url and season.get('name'):
                    season_url = (f'https://{domain}.nrk.no/serie/'
                                  f'backstage/sesong/{season["name"]}')
                if season_url:
                    out.append(drop_none({
                        '_type': 'url', 'url': season_url,
                        'ie_key': 'NRKTVSeason', 'title': season.get('title')}))
        else:
            for season in embedded_seasons:
                out += entries({None: season})
        if embedded.get('extraMaterial'):
            out += entries({None: embedded['extraMaterial']})
        return out


    # ---- dispatch: C++ patterns (flattened, lookahead dropped) ----

    PATTERNS = {
        'NRK': r'(?:nrk:|https?://(?:(?:www\.)?nrk\.no/video/(?:PS\*|[^_]+_)'
               r'|v8[-.]psapi\.nrk\.no/mediaelement/))(?P<id>[^?#&]+)',
        'NRKTV': r'https?://(?:tv|radio)\.nrk(?:super)?\.no/(?:[^/]+/)*'
                 r'(?P<id>[a-zA-Z]{4}\d{8})',
        'NRKSkole': r'https?://(?:www\.)?nrk\.no/skole/?\?.*\bmediaId=(?P<id>\d+)',
        # (?!video|skole) dropped: no lookaround in PyRegex.
        'NRKPlaylist': r'https?://(?:www\.)?nrk\.no/(?:[^/]+/)+(?P<id>[^/]+)',
        'NRKRadioPodkast': r'https?://radio\.nrk\.no/pod[ck]ast/(?:[^/]+/)+'
                           r'(?P<id>l_[\da-f]{8}-[\da-f]{4}-[\da-f]{4}'
                           r'-[\da-f]{4}-[\da-f]{12})',
        'NRKTVDirekte': r'https?://(?:tv|radio)\.nrk\.no/direkte/(?P<id>[^/?#&]+)',
        'NRKTVEpisode': r'https?://tv\.nrk\.no/serie/(?P<id>[^/?#]+/sesong/'
                        r'(?P<season_number>\d+)/episode/(?P<episode_number>\d+))',
        'NRKTVEpisodes': r'https?://tv\.nrk\.no/program/[Ee]pisodes/[^/]+/'
                         r'(?P<id>\d+)',
        'NRKTVSeason': r'https?://(?P<domain>tv|radio)\.nrk\.no/'
                       r'(?P<serie_kind>serie|pod[ck]ast)/(?P<serie>[^/]+)/'
                       r'(?:(?:sesong/)?(?P<id>\d+)|sesong/(?P<id_2>[^/?#&]+))',
        'NRKTVSeries': r'https?://(?P<domain>(?:tv|radio)\.nrk|(?:tv\.)?nrksuper)'
                       r'\.no/(?P<serie_kind>serie|pod[ck]ast)/(?P<id>[^/]+)',
    }
    # Proposed registration order (upstream except NRKSkole before NRKPlaylist).
    ORDER = ['NRK', 'NRKTV', 'NRKSkole', 'NRKPlaylist', 'NRKRadioPodkast',
             'NRKTVDirekte', 'NRKTVEpisode', 'NRKTVEpisodes', 'NRKTVSeason',
             'NRKTVSeries']
    UPSTREAM_ORDER = ['NRK', 'NRKTV', 'NRKPlaylist', 'NRKRadioPodkast',
                      'NRKSkole', 'NRKTVDirekte', 'NRKTVEpisode',
                      'NRKTVEpisodes', 'NRKTVSeason', 'NRKTVSeries']


    def dispatch(url, order=ORDER):
        for key in order:
            if re.match(PATTERNS[key], url):
                return key
        return None


    DISPATCH_CASES = [
        ('nrk:150533', 'NRK'),
        ('nrk:clip/7707d5a3-ebe7-434a-87d5-a3ebe7a34a70', 'NRK'),
        ('http://www.nrk.no/video/PS*150533', 'NRK'),
        ('https://tv.nrk.no/program/MDDP12000117', 'NRKTV'),
        ('https://tv.nrk.no/serie/lindmo/2018/MUHU11006318/avspiller', 'NRKTV'),
        ('https://www.nrk.no/skole/?page=search&q=&mediaId=14099', 'NRKSkole'),
        ('http://www.nrk.no/troms/gjenopplev-1.12270763', 'NRKPlaylist'),
        ('https://radio.nrk.no/podkast/hele_historien/sesong/bortfoert/'
         'l_774d1a2c-7aa7-4965-8d1a-2c7aa7d9652c', 'NRKRadioPodkast'),
        ('https://tv.nrk.no/direkte/nrk1', 'NRKTVDirekte'),
        ('https://tv.nrk.no/serie/hellums-kro/sesong/1/episode/2',
         'NRKTVEpisode'),
        ('https://tv.nrk.no/program/episodes/nytt-paa-nytt/69031',
         'NRKTVEpisodes'),
        ('https://tv.nrk.no/serie/backstage/sesong/1', 'NRKTVSeason'),
        ('https://radio.nrk.no/podkast/hele_historien/sesong/diagnose-kverulant',
         'NRKTVSeason'),
        ('https://tv.nrk.no/serie/backstage', 'NRKTVSeries'),
        ('https://radio.nrk.no/podkast/ulrikkes_univers', 'NRKTVSeries'),
    ]


    def main():
        # Registration order is load-bearing: upstream order misroutes
        # skole URLs to NRKPlaylist once the lookahead is dropped.
        skole = 'https://www.nrk.no/skole/?page=search&q=&mediaId=14099'
        assert dispatch(skole, UPSTREAM_ORDER) == 'NRKPlaylist', \
            dispatch(skole, UPSTREAM_ORDER)
        for url, expected in DISPATCH_CASES:
            got = dispatch(url)
            assert got == expected, (url, got, expected)

        series_info = nrk_info('MDDP12000117', MANIFEST_SERIES,
                               METADATA_SERIES, PROGRAMS_SERIES)
        clip_info = nrk_info('150533', MANIFEST_CLIP, METADATA_CLIP)
        # Canned m3u8 variant counts: master=2, only=1, akamai=1, cdn=1.
        assert len(series_info['formats']) == 3  # 2 hls assets + 1 mp3
        season = entries({None: SEASON_PAGE1,
                          'tv/catalog/series/backstage/seasons/1?page=2':
                          SEASON_PAGE2})
        playlist_ids = re.findall(
            r'class="[^"]*\brich\b[^"]*"[^>]+data-video-id="([^"]+)"',
            PLAYLIST_PAGE)
        episodes_ids = re.findall(r'data-episode=["\']([a-zA-Z]{4}\d{8})',
                                  EPISODES_PAGE)
        print(json.dumps({
            'dispatch': {url: dispatch(url) for url, _ in DISPATCH_CASES},
            'series_info': series_info,
            'clip_info': clip_info,
            'clip_cdn_replaced': cdn_replaced(
                'https://nrk-od-no.telenorcdn.net/od/clip2.m3u8?s=0'),
            'geo': raise_error({'messageType': 'ProgramIsGeoBlocked'}),
            'geo_usage_rights': raise_error(
                {'messageType': 'SomethingElse',
                 'usageRights': {'isGeoBlocked': True}}),
            'expired': raise_error(
                {'messageType': 'ProgramRightsHasExpired'}),
            'season_entries': season,
            'series_tv_entries': series_entries(
                SERIES_TV, 'https://tv.nrk.no/serie/backstage', 'tv'),
            'series_radio_entries': series_entries(
                SERIES_RADIO, 'https://radio.nrk.no/serie/dickie', 'radio'),
            'playlist_ids': playlist_ids,
            'episodes_ids': episodes_ids,
            'skole': {'_type': 'url', 'url': 'nrk:6021'},
        }, ensure_ascii=False, indent=1, default=str))
    main()


def _oracle_rai():
    """Oracle for group34 rai portion of ytdlp.cpp.

    Plain-Python replication of the key transformations in
    group34_draft_rai.cpp / upstream rai.py, using the same canned
    fixtures as group34_draft_rai_test.cpp. No upstream import, no
    network (rai.it / raiplay.it etc. appear only as URL strings).

    Usage: python3 group34_draft_rai_oracle.py
    Prints the expected values the C++ tests assert and asserts them.
    """
    import datetime
    import json
    import math
    import re
    import urllib.parse
    import xml.etree.ElementTree as ET

    UUID = r'[\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-[\da-f]{12}'

    # Registration order = upstream _extractors.py (alphabetical).
    PATTERNS = [
        ('RaiCultura', rf'https?://(www\.)?raicultura\.it/(?!articoli)[^?#]+-(?P<id>{UUID})(?:-[^/?#]+)?\.html'),
        ('Rai', rf'https?://[^/]+\.(?:rai\.(?:it|tv))/.+?-(?P<id>{UUID})(?:-.+?)?\.html'),
        ('RaiNews', rf'https?://(www\.)?rainews\.it/(?!articoli)[^?#]+-(?P<id>{UUID})(?:-[^/?#]+)?\.html'),
        ('RaiPlay', rf'(?P<base>https?://(?:www\.)?raiplay\.it/.+?-(?P<id>{UUID}))\.(?:html|json)'),
        ('RaiPlayLive', r'(?P<base>https?://(?:www\.)?raiplay\.it/dirette/(?P<id>[^/?#&]+))'),
        ('RaiPlayPlaylist', r'(?P<base>https?://(?:www\.)?raiplay\.it/programmi/(?P<id>[^/?#&]+))(?:/(?P<extra_id>[^?#&]+))?'),
        ('RaiPlaySound', rf'(?P<base>https?://(?:www\.)?raiplaysound\.it/.+?-(?P<id>{UUID}))\.(?:html|json)'),
        ('RaiPlaySoundLive', r'(?P<base>https?://(?:www\.)?raiplaysound\.it/(?P<id>[^/?#&]+)$)'),
        ('RaiPlaySoundPlaylist', r'(?P<base>https?://(?:www\.)?raiplaysound\.it/(?:programmi|playlist|audiolibri)/(?P<id>[^/?#&]+))(?:/(?P<extra_id>[^?#&]+))?'),
        ('RaiSudtirol', r'https?://rai(?:bz|sudtirol)\.rai\.it/.+media=(?P<id>\w+)'),
    ]


    def dispatch(url):
        for key, pat in PATTERNS:
            m = re.match(pat, url)
            if m:
                return key, m.groupdict()
        return None, {}


    # ---- small upstream-helper replicas ----

    def join_nonempty(values, delim='-'):
        return delim.join(str(v) for v in values if v)


    def int_or_none(v):
        try:
            return int(v)
        except (TypeError, ValueError):
            return None


    def parse_duration(s):
        if not s:
            return None
        parts = [int(p) for p in str(s).split(':')]
        out = 0
        for p in parts:
            out = out * 60 + p
        return out


    def unified_timestamp(date_str):
        dt = datetime.datetime.strptime(date_str.strip(), '%Y-%m-%d %H:%M:%S')
        return int(dt.replace(tzinfo=datetime.timezone.utc).timestamp())


    def unified_strdate(s):
        for fmt in ('%d/%m/%Y', '%d-%m-%Y %H:%M', '%Y-%m-%d'):
            try:
                return datetime.datetime.strptime(s, fmt).strftime('%Y%m%d')
            except ValueError:
                continue
        return None


    def determine_ext(url, default='unknown_video'):
        path = urllib.parse.urlparse(url).path
        ext = path.rpartition('.')[2]
        return ext if ext and '/' not in ext else default


    # ---- relinker (RaiBaseIE._extract_relinker_info / _fix_m3u8_formats /
    # _create_http_urls), with the m3u8 parse result canned like the C++ test ----

    RELINKER_PLAY_XML = (
        '<Mediapolis><license_url>{}</license_url><is_live>N</is_live>'
        '<duration>01:42:40</duration><geoprotection>N</geoprotection>'
        '<url type="content">https://cdn.example.com/'
        'vod_250,1200,5000.csmil/playlist.m3u8</url></Mediapolis>')

    # _extract_m3u8_formats output for kRaiM3u8Play (before _fix_m3u8_formats).
    HLS_FORMATS = [
        {'url': 'https://cdn.example.com/vod_250,1200,5000.csmil/chunklist_b250.m3u8',
         'tbr': 250, 'width': 352, 'height': 198,
         'vcodec': 'avc1.4d401e', 'acodec': 'mp4a.40.2'},
        {'url': 'https://cdn.example.com/vod_250,1200,5000.csmil/chunklist_b1200.m3u8',
         'tbr': 1200, 'width': 736, 'height': 414,
         'vcodec': 'avc1.4d401f', 'acodec': 'mp4a.40.2'},
        {'url': 'https://cdn.example.com/vod_250,1200,5000.csmil/chunklist_b128_ao.m3u8',
         'tbr': 128, 'acodec': 'mp4a.40.2'},
        {'url': 'https://cdn.example.com/vod_250,1200,5000.csmil/chunklist_b5000_vo.m3u8',
         'tbr': 5000, 'width': 1920, 'height': 1080, 'vcodec': 'avc1.640028'},
    ]

    QUALITY = {
        250: [352, 198], 400: [512, 288], 600: [512, 288], 700: [512, 288],
        800: [700, 394], 1200: [736, 414], 1500: [920, 518],
        1800: [1024, 576], 2400: [1280, 720], 3200: [1440, 810],
        3600: [1440, 810], 5000: [1920, 1080], 10000: [1920, 1080],
    }


    def fix_m3u8_formats(fmts):
        fmts = [dict(f) for f in fmts]
        for f in fmts:
            if not f.get('acodec'):
                f['acodec'] = 'mp4a'
            if not f.get('vcodec'):
                f['vcodec'] = 'avc1'
            man_url = f['url']
            if re.search(r'chunklist(?:_b\d+)*_ao[_.]', man_url):
                f['vcodec'] = 'none'
            elif re.search(r'chunklist(?:_b\d+)*_vo[_.]', man_url):
                f['acodec'] = 'none'
            else:
                if f['acodec'] == 'none':
                    f['acodec'] = 'mp4a'
                if f['vcodec'] == 'none':
                    f['vcodec'] = 'avc1'
        return fmts


    def create_http_urls(manifest_url, relinker_url, fmts):
        def percentage(number, target, pc=20, roof=125):
            if not number or number < 0:
                return False
            return abs(target - number) < min(float(number) * pc / 100.0, roof)

        def get_format_info(tbr):
            br = int_or_none(tbr)
            if len(fmts) == 1 and not br:
                br = fmts[0].get('tbr')
            tbr = math.floor(br / 100) * 100 if br and br > 300 else 250
            format_copy = [None, None]
            for f in fmts:
                if f.get('tbr') and percentage(tbr, f['tbr']):
                    format_copy[0] = f.copy()
                if [f.get('width'), f.get('height')] == QUALITY.get(tbr):
                    format_copy[1] = f.copy()
                    format_copy[1]['tbr'] = tbr
            format_copy = format_copy[0] or format_copy[1] or {}
            if format_copy:
                return {
                    'format_id': f'https-{tbr}',
                    'width': format_copy.get('width'),
                    'height': format_copy.get('height'),
                    'tbr': format_copy.get('tbr') or tbr,
                    'vcodec': format_copy.get('vcodec') or 'avc1',
                    'acodec': format_copy.get('acodec') or 'mp4a',
                    'fps': format_copy.get('fps') or 25,
                }
            return {
                'format_id': f'https-{tbr}',
                'width': QUALITY[tbr][0], 'height': QUALITY[tbr][1],
                'tbr': tbr, 'vcodec': 'avc1', 'acodec': 'mp4a', 'fps': 25,
            }

        fmts = [f for f in fmts
                if f.get('vcodec') != 'none' and f.get('acodec') != 'none']
        mobj = re.search(
            r'/(?P<id>\w+)(?:_(?P<quality>[\d,]+))?(?:\.mp4)?(?:\.csmil)?/playlist\.m3u8',
            manifest_url)
        if not mobj:
            return []
        qualities = mobj.group('quality').split(',') if mobj.group('quality') else ['*']
        return [{
            'url': f'{relinker_url}&overrideUserAgentRule=mp4-{q}',
            'protocol': 'https', 'ext': 'mp4', **get_format_info(q),
        } for q in filter(None, qualities)]


    def relinker_info(xml_text, hls_formats=None, audio_only=False):
        root = ET.fromstring(xml_text)

        def xpath(path, default=None):
            el = root.find(path)
            return el.text if el is not None and el.text else default

        assert xpath('./license_url', '{}') == '{}'  # else DRM
        is_live = xpath('./is_live', 'N') == 'Y'
        duration = parse_duration(xpath('./duration'))
        media_url = root.find('./url[@type="content"]').text
        geoprotection = xpath('./geoprotection', 'N') == 'Y'
        ext = determine_ext(media_url).lower()
        formats = []
        if ext == 'mp3':
            formats.append({'url': media_url, 'vcodec': 'none',
                            'acodec': 'mp3', 'format_id': 'https-mp3'})
        elif ext == 'm3u8' or 'format=m3u8' in media_url:
            formats.extend(fix_m3u8_formats(hls_formats or []))
        elif ext == 'mp4':
            bitrate = int_or_none(xpath('./bitrate'))
            formats.append({
                'url': media_url,
                'tbr': bitrate if bitrate and bitrate > 0 else None,
                'format_id': join_nonempty(['https', bitrate]),
            })
        else:
            raise ValueError(f'Unrecognized media extension "{ext}"')
        if (not formats and geoprotection) or '/video_no_available.mp4' in media_url:
            raise ValueError('geo restricted: IT')
        if not audio_only and not is_live:
            formats.extend(create_http_urls(
                media_url, 'https://relinker.example.com/relinker?id=play1',
                formats))
        return {'is_live': is_live, 'duration': duration, 'formats': formats}


    # ---- subtitles / thumbnails ----

    def extract_subtitles(url, video_data):
        subtitles = {}
        array = list(video_data.get('subtitlesArray')
                     or video_data.get('subtitleList') or [])
        for k in ('subtitles', 'subtitlesUrl'):
            array.append({'url': video_data.get(k)})
        for sub in array:
            sub_url = sub.get('url')
            if sub_url and isinstance(sub_url, str):
                lang = sub.get('language') or 'it'
                sub_url = urllib.parse.urljoin(url, sub_url)
                sub_ext = determine_ext(sub_url, 'srt')
                subtitles.setdefault(lang, []).append(
                    {'ext': sub_ext, 'url': sub_url})
                if sub_ext == 'stl':
                    subtitles[lang].append(
                        {'ext': 'srt', 'url': sub_url[:-3] + 'srt'})
        return subtitles


    def thumbnails_list(thumbs, url):
        return [{'url': urllib.parse.urljoin(url, t)}
                for t in (thumbs or {}).values() if t]


    def main():
        # Dispatch, incl. overlaps and the (?!articoli) guard.
        cases = {
            'https://www.raiplay.it/video/2014/04/Report-cb27157f-9dd0-4aee-b788-b1f67643a391.html': 'RaiPlay',
            'http://www.raiplay.it/dirette/rainews24': 'RaiPlayLive',
            'https://www.raiplay.it/programmi/nondirloalmiocapo/episodi/stagione-2/': 'RaiPlayPlaylist',
            'https://www.raiplaysound.it/audio/2021/12/X-1ebae2a7-7cdb-42bb-842e-fe0d193e9707.html': 'RaiPlaySound',
            'https://www.raiplaysound.it/radio2': 'RaiPlaySoundLive',
            'https://www.raiplaysound.it/programmi/ilruggitodelconiglio/puntate/prima-stagione-1995': 'RaiPlaySoundPlaylist',
            'https://www.raisport.rai.it/dl/raiSport/media/x-04a9f4bd-b563-40cf-82a6-aad3529cb4a9.html': 'Rai',
            'https://www.rainews.it/video/2024/02/x-31e8017c-845c-43f5-9c48-245b43c3a079.html': 'RaiNews',
            'https://www.raicultura.it/letteratura/articoli/2018/12/x-05ba8775-82b5-45c5-a89d-dd955fbde1fb.html': 'RaiCultura',
            'https://raisudtirol.rai.it/la/index.php?media=Ptv1619729460': 'RaiSudtirol',
            'https://raibz.rai.it/de/index.php?media=Ptv1751660400': 'RaiSudtirol',
            # Overlap: dirette/<slug>-<uuid>.html -> RaiPlay (upstream order).
            'https://www.raiplay.it/dirette/x-cb27157f-9dd0-4aee-b788-b1f67643a391.html': 'RaiPlay',
            # Guard: articoli directly under host -> no RaiNews match.
            'https://www.rainews.it/articoli/2024/x-31e8017c-845c-43f5-9c48-245b43c3a079.html': None,
        }
        for url, expected in cases.items():
            key, groups = dispatch(url)
            assert key == expected, (url, key, expected)
            print(f'dispatch {expected}: id={groups.get("id")}')

        # RaiPlay metadata transforms.
        assert int_or_none('2013/14') is None  # season_number dropped
        assert unified_timestamp('2014-04-08 00:00:00') == 1396915200
        assert unified_timestamp('2021-12-01 00:00:00') == 1638316800
        assert parse_duration('01:42:40') == 6160
        assert parse_duration('01:34:45') == 5685
        assert parse_duration('29:18') == 1758
        print('timestamp play:', 1396915200, 'sound:', 1638316800)

        # Relinker: 4 hls (ao/vo fixes) + 3 created https formats.
        info = relinker_info(RELINKER_PLAY_XML, HLS_FORMATS)
        assert info['is_live'] is False and info['duration'] == 6160
        fmts = info['formats']
        assert len(fmts) == 7, fmts
        assert fmts[2]['vcodec'] == 'none'   # chunklist_b128_ao
        assert fmts[3]['acodec'] == 'none'   # chunklist_b5000_vo
        assert fmts[4]['format_id'] == 'https-250'
        assert (fmts[4]['width'], fmts[4]['height'], fmts[4]['fps']) == (352, 198, 25)
        assert fmts[4]['url'].endswith('overrideUserAgentRule=mp4-250')
        assert fmts[6]['format_id'] == 'https-5000'
        assert (fmts[6]['width'], fmts[6]['height']) == (1920, 1080)
        assert fmts[6]['vcodec'] == 'avc1' and fmts[6]['acodec'] == 'mp4a'
        for f in fmts:
            print('format:', json.dumps(f, ensure_ascii=False, sort_keys=True))

        # Relinker mp4 / mp3 / geo branches.
        mp4 = relinker_info(
            '<Mediapolis><is_live>N</is_live><duration>29:18</duration>'
            '<bitrate>1200</bitrate><url type="content">'
            'https://cdn.example.com/movie.mp4</url></Mediapolis>')
        assert mp4['formats'][0]['format_id'] == 'https-1200'
        assert mp4['formats'][0]['tbr'] == 1200 and len(mp4['formats']) == 1
        mp3 = relinker_info(
            '<Mediapolis><is_live>N</is_live><duration>01:34:45</duration>'
            '<url type="content">https://cdn.example.com/audio.mp3</url>'
            '</Mediapolis>', audio_only=True)
        assert mp3['formats'] == [{'url': 'https://cdn.example.com/audio.mp3',
                                   'vcodec': 'none', 'acodec': 'mp3',
                                   'format_id': 'https-mp3'}]
        try:
            relinker_info(
                '<Mediapolis><geoprotection>Y</geoprotection>'
                '<url type="content">https://cdn.example.com/'
                'video_no_available.mp4</url></Mediapolis>')
            raise AssertionError('geo not raised')
        except ValueError as e:
            assert 'IT' in str(e)
        print('relinker mp4/mp3/geo ok')

        # Subtitles: stl derives srt; subtitles key appended; null skipped.
        subs = extract_subtitles(
            'https://www.raiplay.it/video/2014/04/Report-cb27157f.html',
            {'subtitlesArray': [{'url': '/subs/it.stl', 'language': 'it'},
                                {'url': 'https://cdn.example.com/en.srt',
                                 'language': 'en'}],
             'subtitles': '/subs/main.srt', 'subtitlesUrl': None})
        assert [s['ext'] for s in subs['it']] == ['stl', 'srt', 'srt']
        assert subs['it'][1]['url'] == 'https://www.raiplay.it/subs/it.srt'
        assert len(subs['en']) == 1
        print('subtitles:', json.dumps(subs, sort_keys=True))

        thumbs = thumbnails_list(
            {'a': '/dl/img/a.jpg', 'b': 'https://cdn.example.com/b.jpg', 'c': ''},
            'https://www.raiplay.it/video/x.html')
        assert thumbs == [{'url': 'https://www.raiplay.it/dl/img/a.jpg'},
                          {'url': 'https://cdn.example.com/b.jpg'}]
        print('thumbnails:', thumbs)

        # RaiPlayPlaylist extra_id matching.
        extra = 'episodi/stagione-2/'.upper().rstrip('/')
        joined = join_nonempty(['Episodi', 'Stagione 2'], '/').replace(' ', '-').upper()
        assert extra == joined == 'EPISODI/STAGIONE-2'
        assert join_nonempty(['Non dirlo al mio capo', 'Stagione 2'], ' - ') \
            == 'Non dirlo al mio capo - Stagione 2'
        # RaiPlaySoundPlaylist id suffix.
        suffix = 'puntate/prima-stagione-1995'.replace('/', '_')
        assert f'ilruggitodelconiglio_{suffix}' \
            == 'ilruggitodelconiglio_puntate_prima-stagione-1995'
        # Sound relinker dedup (C++ first-seen order; upstream set()).
        relinkers = []
        for r in ['https://relinker.example.com/relinker?id=sound1'] * 2:
            if r not in relinkers:
                relinkers.append(r)
        assert len(relinkers) == 1
        print('playlist extra/id transforms ok')

        # RaiNews/RaiCultura/RaiIE dates (day-first).
        assert unified_strdate('25/02/2024') == '20240225'
        assert unified_strdate('06/12/2018') == '20181206'
        assert unified_strdate('12/06/2014') == '20140612'
        assert unified_strdate('03/11/2016') == '20161103'
        # RaiSudtirol title/date/id.
        assert join_nonempty(["Euro: trasmisciun d'economia",
                              '29-04-2021 20:51'], ' - ') \
            == "Euro: trasmisciun d'economia - 29-04-2021 20:51"
        assert unified_strdate('29-04-2021 20:51') == '20210429'
        _, groups = dispatch(
            'https://raisudtirol.rai.it/it/kidsplayer.php?lang=it&media=GUGGUG_P1.smil')
        assert groups['id'] == 'GUGGUG_P1'
        print('dates/sudtirol ok')
        print('oracle rai: all assertions passed')
    main()


if __name__ == '__main__':
    _oracle_nrk()
    _oracle_rai()
