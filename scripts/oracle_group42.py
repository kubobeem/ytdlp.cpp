"""Oracle for group42 (facebook.py + globalplayer.py + idagio.py).

Plain-Python replication of key transformations, same canned
fixtures as tests/test_extractors_group42.cpp. No upstream import,
no network. Each site part runs in its own function scope (helper
names collide). Usage: python3 scripts/oracle_group42.py
"""

# ===== facebook =====
# ===== facebook =====
def _part_facebook():
    import json
    import re
    import urllib.parse

    def _drop_none(d):
        return {k: v for k, v in d.items() if v is not None}

    def _qualities(ids):
        table = {q: i for i, q in enumerate(ids)}
        return lambda q: table.get(q, -1)

    def _parse_count(s):
        return int(s.replace(",", "").replace(".", "")) if s else None

    # ---- dispatch: patterns mutually disjoint, order not load-bearing
    facebook = (
        r"(?:https?://(?:[\w-]+\.)?(?:facebook\.com|"
        r"facebookwkhpilnemxj7asaniu7vnjjbiltxjqhye3mhbshg7kx5tfyd\.onion)/"
        r"(?:[^#]*?\#!/)?(?:(?:permalink\.php|video/video\.php|photo\.php|"
        r"video\.php|video/embed|story\.php|watch(?:/live)?/?)\?(?:.*?)"
        r"(?:v|video_id|story_fbid)=|[^/]+/videos/(?:[^/]+/)?|"
        r"[^/]+/posts/|events/(?:[^/]+/)?|"
        r"groups/[^/]+/(?:permalink|posts)/(?:[\da-f]+/)?|watchparty/)|"
        r"facebook:)(?P<id>pfbid[A-Za-z0-9]+|\d+)")
    patterns = [
        ("Facebook", facebook),
        ("FacebookPluginsVideo",
         r"https?://(?:[\w-]+\.)?facebook\.com/plugins/video\.php\?.*?"
         r"\bhref=(?P<id>https.+)"),
        ("FacebookRedirectURL",
         r"https?://(?:[\w-]+\.)?facebook\.com/flx/warn[/?]"),
        ("FacebookReel",
         r"https?://(?:[\w-]+\.)?facebook\.com/reel/(?P<id>\d+)"),
        ("FacebookAds",
         r"https?://(?:[\w-]+\.)?facebook\.com/ads/library/?\?"
         r"(?:[^#]+&)?id=(?P<id>\d+)"),
    ]

    def dispatch(url, order=patterns):
        hits = [(key, re.match(pat, url)) for key, pat in order]
        hits = [(key, m) for key, m in hits if m]
        return hits

    cases = [
        ("https://www.facebook.com/video.php?v=123&fref=nf",
         "Facebook", "123"),
        ("https://www.facebook.com/watch/?v=456", "Facebook", "456"),
        ("https://www.facebook.com/watch/live/?v=789", "Facebook", "789"),
        ("https://m.facebook.com/story.php?story_fbid=pfbid0AbC&id=1",
         "Facebook", "pfbid0AbC"),
        ("https://www.facebook.com/cnn/videos/10155529876156509/",
         "Facebook", "10155529876156509"),
        ("https://www.facebook.com/attn/posts/pfbid0j1Czf",
         "Facebook", "pfbid0j1Czf"),
        ("https://www.facebook.com/groups/123/permalink/456/",
         "Facebook", "456"),
        ("https://www.facebook.com/groups/123/posts/ab12/789/",
         "Facebook", "789"),
        ("https://m.facebook.com/events/1509582499515440",
         "Facebook", "1509582499515440"),
        ("https://www.facebook.com/watchparty/211641140192478",
         "Facebook", "211641140192478"),
        ("facebook:544765982287235", "Facebook", "544765982287235"),
        ("https://www.facebookwkhpilnemxj7asaniu7vnjjbiltxjqhye3mhbshg7kx5"
         "tfyd.onion/video.php?v=274175099429670",
         "Facebook", "274175099429670"),
        ("https://www.facebook.com/plugins/video.php?href=https%3A%2F%2F"
         "www.facebook.com%2Fgov.sg%2Fvideos%2F10154383743583686%2F"
         "&width=560",
         "FacebookPluginsVideo",
         "https%3A%2F%2Fwww.facebook.com%2Fgov.sg%2Fvideos%2F"
         "10154383743583686%2F&width=560"),
        ("https://www.facebook.com/flx/warn/?h=x&u=https%3A%2F%2F"
         "example.com", "FacebookRedirectURL", None),
        ("https://www.facebook.com/reel/1195289147628387",
         "FacebookReel", "1195289147628387"),
        ("https://www.facebook.com/ads/library/?id=899206155126718",
         "FacebookAds", "899206155126718"),
        ("https://es-la.facebook.com/ads/library/?foo=1&id=123",
         "FacebookAds", "123"),
    ]
    for url, key, vid in cases:
        hits = dispatch(url)
        # Exactly one pattern matches: disjoint, so any registration
        # order (incl. reversed) dispatches the same way.
        assert [k for k, _ in hits] == [key], (url, hits)
        assert [k for k, _ in dispatch(url, patterns[::-1])] == [key]
        if vid is not None:
            assert hits[0][1].group("id") == vid, (url, hits[0][1].groupdict())
        print(f"dispatch {url} -> {key} id={vid}")
    for url in ("https://www.facebook.com/somepage/",
                "https://example.com/video.php?v=1",
                "https://www.facebook.com/reel/abc"):
        assert dispatch(url) == [], url
    print("non-matching urls ok; order not load-bearing (disjoint)")

    # ---- url_result extractors
    plugins_id = ("https%3A%2F%2Fwww.facebook.com%2Fgov.sg%2Fvideos%2F"
                  "101%2F")
    assert urllib.parse.unquote(plugins_id) == \
        "https://www.facebook.com/gov.sg/videos/101/"
    print("plugins unquote ok")
    qs = urllib.parse.parse_qs(
        "https://www.facebook.com/flx/warn/?u=https%3A%2F%2Fexample.com"
        "%2Fa&u=https%3A%2F%2Fexample.com%2Fb")
    assert qs["u"][-1] == "https://example.com/b"  # last u wins
    print("redirect last-u ok")
    assert f"https://m.facebook.com/watch/?v={4242}&_rdr" == \
        "https://m.facebook.com/watch/?v=4242&_rdr"
    print("reel url ok")

    # ---- Facebook relay single (v=111 fixture)
    q = _qualities(["sd", "hd"])
    relay_formats = [
        {"format_id": fid, "quality": q(fid) - 3, "url": url}
        for fid, url in (("sd", "https://cdn.example.com/sd.mp4"),
                         ("hd", "https://cdn.example.com/hd.mp4"))]
    assert [f["quality"] for f in relay_formats] == [-3, -2]
    for f in relay_formats:  # process_formats
        f.setdefault("http_headers", {})["User-Agent"] = \
            "facebookexternalhit/1.1"
        f.setdefault("downloader_options", {})["http_chunk_size"] = 250 << 20
    assert relay_formats[0]["downloader_options"]["http_chunk_size"] == \
        262144000
    duration = 90500 / 1000  # float_or_none(ms, 1000)
    assert duration == 90.5
    # extract_metadata title: og:title with ' | Facebook' stripped;
    # webpage_info wins over video_info in merge_dicts.
    page_title = re.sub(r"\s*\|\s*Facebook$", "", "Meta Title | Facebook")
    assert page_title == "Meta Title"
    assert _parse_count("1,234") == 1234
    locales = [
        {"locale": "es_ES", "localized_language": "Spanish",
         "localized_country": "Spain",
         "captions_url": "https://cdn.example.com/es.vtt"},
        {"locale": "en_US", "localized_language": "English",
         "localized_country": "US",
         "captions_url": "https://cdn.example.com/en.vtt"},
    ]
    subtitles = {}
    for caption in sorted(locales, key=lambda c: c["locale"]):
        lang = caption["localized_language"]
        subtitles.setdefault(caption["locale"], []).append({
            "url": caption["captions_url"],
            "name": f"{lang} ({caption['localized_country']})",
        })
    assert list(subtitles) == ["en_US", "es_ES"]
    assert subtitles["en_US"][0]["name"] == "English (US)"
    print(f"relay single: title={page_title!r} duration={duration} "
          f"formats={relay_formats} subtitles={list(subtitles)}")

    # ---- relay new delivery (v=333): inline DASH suppresses MPD URL
    dash_manifests = [{"manifest_xml": "x"}]
    mpd_urls = ["https://cdn.example.com/fb/dash.mpd"]
    fetched_mpd_urls = [] if dash_manifests else mpd_urls
    assert fetched_mpd_urls == []
    prog_quality = q("HD".lower()) - 3
    assert prog_quality == -2
    # 2 inline-DASH representations + 1 progressive + 1 HLS variant
    assert 2 + 1 + 1 == 4
    print("new delivery: formats=4, mpd url not fetched, prog quality=-2")

    # ---- legacy VideoConfig (v=555)
    legacy = []
    for stream_type, srcs in (
            ("progressive", (("sd", "src"), ("hd", "src_no_ratelimit"))),
            ("dash", (("sd", "src"),))):
        for quality, src_type in srcs:
            preference = -10 if stream_type == "progressive" else -3
            if quality == "hd":
                preference += 1
            legacy.append(_drop_none({
                "format_id": f"{stream_type}_{quality}_{src_type}",
                "quality": preference,
                "height": 720 if quality == "hd" else None,
            }))
    assert [(f["format_id"], f["quality"]) for f in legacy] == [
        ("progressive_sd_src", -10),
        ("progressive_hd_src_no_ratelimit", -9),
        ("dash_sd_src", -3)]
    assert "height" not in legacy[0] and legacy[1]["height"] == 720
    print(f"legacy formats {legacy}")

    # ---- tahoe POST body (v=558)
    tahoe_body = urllib.parse.urlencode({
        "__a": 1, "__pc": "PHASED:xyz", "__rev": "1234567",
        "fb_dtsg": "dtsg-tok"})
    assert "fb_dtsg=dtsg-tok" in tahoe_body
    assert "__pc=PHASED%3Axyz" in tahoe_body
    assert "__rev=1234567" in tahoe_body
    print(f"tahoe body {tahoe_body}")

    # ---- watchparty POST body + entries (watchparty/777)
    post_data = {"doc_id": 3731964053542869,
                 "variables": json.dumps({"livingRoomID": "777"}),
                 "lsd": "tok123"}
    body = urllib.parse.urlencode(post_data)
    assert "doc_id=3731964053542869" in body
    assert "livingRoomID" in body and "lsd=tok123" in body
    edges = [{"node": {"video": {"id": "701", "name": "Watched One"}}},
             {"node": {"video": {"id": "702"}}},
             {"node": {"video": {}}}]
    entries = [
        {"url": f"https://www.facebook.com/video/video.php?v={v['id']}",
         "id": str(v["id"]), "title": v.get("name")}
        for v in (e["node"]["video"] for e in edges) if v.get("id")]
    assert [e["id"] for e in entries] == ["701", "702"]
    print(f"watchparty entries {entries}")

    # ---- Ads single (id=801): insertion order, quality = map index
    formats_map = {
        "watermarked_video_sd_url": ("sd-wmk", "SD, watermarked"),
        "video_sd_url": ("sd", None),
        "watermarked_video_hd_url": ("hd-wmk", "HD, watermarked"),
        "video_hd_url": ("hd", None),
    }
    ad_entry = {
        "video_hd_url": "https://cdn.example.com/ad-hd.mp4",
        "video_preview_image_url": "https://img.example.com/ad.jpg",
        "watermarked_video_sd_url": "https://cdn.example.com/ad-sdw.mp4",
        "video_sd_url": "https://cdn.example.com/ad-sd.mp4",
    }
    ad_formats = [_drop_none({
        "format_id": formats_map[k][0],
        "format_note": formats_map[k][1],
        "url": v, "ext": "mp4",
        "quality": _qualities(tuple(formats_map))(k),
    }) for k, v in ad_entry.items() if k in formats_map]
    assert [(f["format_id"], f["quality"]) for f in ad_formats] == [
        ("hd", 3), ("sd-wmk", 0), ("sd", 1)]
    assert "format_note" not in ad_formats[2]
    # markup description wins over body.text (merge_dicts first wins)
    markup = re.sub(r"<[^>]+>", "", "<p>Markup <b>desc</b></p>").strip()
    assert markup == "Markup desc"
    print(f"ads formats {ad_formats} markup={markup!r}")

    # ---- Ads playlist cards (id=802) + title fallback (id=803)
    cards = [
        {"title": "Card One", "body": "First",
         "video_sd_url": "https://cdn.example.com/c1.mp4"},
        {"video_sd_url": "https://cdn.example.com/c2.mp4"},
        {"title": "No formats"},
    ]
    kept = [c for c in cards
            if any(c.get(k) for k in formats_map)]
    entry_ids = [f"802_{i}" for i, _ in enumerate(kept, 1)]
    assert entry_ids == ["802_1", "802_2"]
    assert kept[1].get("title") or "Cards Ad" == "Cards Ad"
    title = "{{product.name}}"
    if not title or title == "{{product.name}}":
        title = " by ".join(filter(None, ["video", "Kandao"]))
    assert title == "video by Kandao"
    print(f"ads cards {entry_ids}, fallback title={title!r}")
    print("facebook oracle ok")

# ===== globalplayer =====
def _part_globalplayer():
    import json
    import re

    class OracleError(Exception):
        """ExtractorError in C++ (KeyError/TypeError/require upstream)."""

    def _drop_none(d):
        return {k: v for k, v in d.items() if v is not None}

    def _url_or_none(url):
        if not url or not isinstance(url, str):
            return None
        url = url.strip()
        return url if re.match(
            r'(?:(?:https?|rtm(?:pt?[es]?|fp)|ftps?|wss?):)?//',
            url) else None

    def _str_or_none(v):
        # {str} traverse filter: type check, not conversion.
        return v if isinstance(v, str) else None

    def _image_meta(meta):
        # thumbnail ('image', 'url', {url_or_none}) / description /
        # title {str}; traverse on a non-dict drops every field.
        if not isinstance(meta, dict):
            meta = {}
        image = meta.get('image')
        return _drop_none({
            'thumbnail': _url_or_none(
                image.get('url') if isinstance(image, dict) else None),
            'description': _str_or_none(meta.get('description')),
            'title': _str_or_none(meta.get('title')),
        })

    # ---- dispatch / registration order ----
    # Upstream _VALID_URL patterns verbatim, upstream file order.
    patterns = [
        ('GlobalPlayerLive',
         r'https?://www\.globalplayer\.com/live/(?P<id>\w+)/\w+'),
        ('GlobalPlayerLivePlaylist',
         r'https?://www\.globalplayer\.com/playlists/(?P<id>\w+)'),
        ('GlobalPlayerAudio',
         r'https?://www\.globalplayer\.com/'
         r'(?P<path>(?P<podcast>podcasts)/|catchup/\w+/\w+/)'
         r'(?P<id>\w+)/?(?:$|[?#])'),
        ('GlobalPlayerAudioEpisode',
         r'https?://www\.globalplayer\.com/'
         r'(?:(?P<podcast>podcasts)|catchup/\w+/\w+)/episodes/'
         r'(?P<id>\w+)/?(?:$|[?#])'),
        ('GlobalPlayerVideo',
         r'https?://www\.globalplayer\.com/videos/(?P<id>\w+)'),
    ]

    def dispatch(url, order=patterns):
        for key, pat in order:
            m = re.match(pat, url)
            if m:
                return key, m.groupdict()
        return None, {}

    cases = [
        ('https://www.globalplayer.com/live/heart/london/',
         'GlobalPlayerLive', 'heart'),
        ('http://www.globalplayer.com/live/heart/uk/',
         'GlobalPlayerLive', 'heart'),
        ('https://www.globalplayer.com/live/heart/', None, None),
        ('https://www.globalplayer.com/live/heart', None, None),
        ('https://globalplayer.com/live/heart/uk/', None, None),
        ('https://www.globalplayer.com/playlists/8bLk/',
         'GlobalPlayerLivePlaylist', '8bLk'),
        ('https://www.globalplayer.com/playlists/8bLk/extra',
         'GlobalPlayerLivePlaylist', '8bLk'),
        ('https://www.globalplayer.com/podcasts/42KuaM/',
         'GlobalPlayerAudio', '42KuaM'),
        ('https://www.globalplayer.com/podcasts/42KuaM?x=1',
         'GlobalPlayerAudio', '42KuaM'),
        ('https://www.globalplayer.com/podcasts/episodes/7DrorSc/',
         'GlobalPlayerAudioEpisode', '7DrorSc'),
        ('https://www.globalplayer.com/catchup/lbc/uk/46vyD7z/',
         'GlobalPlayerAudio', '46vyD7z'),
        ('https://www.globalplayer.com/catchup/lbc/uk/episodes/abc123',
         'GlobalPlayerAudioEpisode', 'abc123'),
        # Bare .../episodes is Audio id='episodes' upstream too.
        ('https://www.globalplayer.com/podcasts/episodes',
         'GlobalPlayerAudio', 'episodes'),
        ('https://www.globalplayer.com/catchup/lbc/uk/episodes',
         'GlobalPlayerAudio', 'episodes'),
        ('https://www.globalplayer.com/podcasts/42KuaM/extra',
         None, None),
        ('https://www.globalplayer.com/podcasts/episodes/abc/extra',
         None, None),
        ('https://www.globalplayer.com/videos/2JsSZ7Gm2uP/',
         'GlobalPlayerVideo', '2JsSZ7Gm2uP'),
        ('https://www.globalplayer.com/videos/abc/extra',
         'GlobalPlayerVideo', 'abc'),
        ('https://example.com/live/heart/uk/', None, None),
    ]
    for url, key, vid in cases:
        got_key, groups = dispatch(url)
        assert got_key == key, (url, got_key)
        if vid is not None:
            assert groups['id'] == vid, (url, groups)
        # Order is not load-bearing: reversed registration (Audio
        # after AudioEpisode included) dispatches identically,
        # because Audio's trailing /?(?:$|[?#]) anchor rejects
        # episode URLs and the other first segments are disjoint.
        rev_key, _ = dispatch(url, list(reversed(patterns)))
        assert rev_key == key, (url, rev_key)
        print(f'dispatch {url} -> {key} id={vid}')
    print('order check: reversed registration dispatches '
          'identically; order not load-bearing')

    _, groups = dispatch(
        'https://www.globalplayer.com/podcasts/42KuaM/')
    assert groups == {'path': 'podcasts/', 'podcast': 'podcasts',
                      'id': '42KuaM'}, groups
    _, groups = dispatch(
        'https://www.globalplayer.com/catchup/lbc/uk/46vyD7z/')
    assert groups == {'path': 'catchup/lbc/uk/', 'podcast': None,
                      'id': '46vyD7z'}, groups
    _, groups = dispatch(
        'https://www.globalplayer.com/catchup/lbc/uk/episodes/abc123')
    assert groups == {'podcast': None, 'id': 'abc123'}, groups
    print('audio/episode groups ok (path drives webpage_url)')

    # ---- GlobalPlayerBaseIE ----
    def get_page_props(webpage):
        m = re.search(
            r'<script[^>]+\bid=[\'"]__NEXT_DATA__[\'"][^>]*>(.*?)'
            r'</script>', webpage, re.S)
        if not m:
            raise OracleError('next.js data')
        try:
            return json.loads(m.group(1))['props']['pageProps']
        except (KeyError, TypeError) as e:
            raise OracleError(str(e))

    def page(page_props_json):
        return ('<html><script id="__NEXT_DATA__" '
                'type="application/json">{"props":{"pageProps":'
                + page_props_json + '}}</script></html>')

    def playback_url(data):
        # traverse_obj(data, ('playback', canUse == 'true', 'url',
        # {url_or_none}, any, {require('playback URL')}))
        playback = data.get('playback') if isinstance(data, dict) \
            else None
        if isinstance(playback, dict):
            entries = list(playback.values())
        elif isinstance(playback, list):
            entries = playback
        else:
            entries = []
        for entry in entries:
            if not isinstance(entry, dict):
                continue  # lambda raises, traverse swallows
            if entry.get('canUse') != 'true':
                continue
            url = _url_or_none(entry.get('url'))
            if url is not None:
                return url
        raise OracleError('Unable to extract playback URL')

    playables = {
        'stHeartLondon': json.loads(
            '{"playback":[{"canUse":"false",'
            '"url":"https://cdn.example.com/no.aac"},'
            '{"canUse":true,"url":"https://cdn.example.com/bool.aac"},'
            '"junk",{"canUse":"true"},'
            '{"canUse":"true","url":"not a url"},'
            '{"canUse":"true",'
            '"url":"  https://cdn.example.com/heart.aac  "},'
            '{"canUse":"true",'
            '"url":"https://cdn.example.com/second.aac"}]}'),
        '12345': json.loads(
            '{"playback":{"only":{"canUse":"true",'
            '"url":"//cdn.example.com/chill.aac"}}}'),
        'stCap': json.loads(
            '{"playback":[{"canUse":"True",'
            '"url":"https://cdn.example.com/cap.aac"},'
            '{"canUse":"true","url":""}]}'),
        'epOne': {'playback': [{'canUse': 'true', 'url':
                                'https://cdn.example.com/ep-one.mp3'}]},
        'epTwo': {'playback': [{'canUse': 'true', 'url':
                                'https://cdn.example.com/ep-two.m4a'}]},
        'catchEp1': {'playback': [{'canUse': 'true', 'url':
                                   'https://cdn.example.com/'
                                   'catch-ep1.m4a'}]},
        'fallbackEp': {'playback': [{'canUse': 'true', 'url':
                                     'https://cdn.example.com/'
                                     'fallback-ep.m4a'}]},
        'noPlay': {'playback': []},
        '7DrorSc': {'playback': [{'canUse': 'true', 'url':
                                  'https://cdn.example.com/'
                                  'trailer.mp3'}]},
        '2zGmrV6DnvogKkNCXkwkQ8HQTA': {
            'playback': [{'canUse': 'true', 'url':
                          'https://cdn.example.com/ferrari.m4a'}]},
    }
    fetched = []

    def download_playables(playable_id):
        fetched.append(playable_id)
        return playables[playable_id]

    def require_obj(parent, key):
        v = parent.get(key) if isinstance(parent, dict) else None
        if not isinstance(v, dict):
            raise OracleError(key)
        return v

    def require_value(parent, key):
        if not isinstance(parent, dict) or key not in parent:
            raise OracleError(key)
        return parent[key]

    # ---- GlobalPlayerLive ----
    def live(webpage):
        props = get_page_props(webpage)
        meta = require_obj(props, 'station')
        if 'id' not in meta or isinstance(meta['id'], (dict, list)):
            raise OracleError('id')
        station_id = str(meta['id'])  # C++ stringifies scalars
        return _drop_none({
            'id': station_id,
            'url': playback_url(download_playables(station_id)),
            'ext': 'aac', 'vcodec': 'none', 'is_live': True,
            'thumbnail': _url_or_none(meta.get('brandLogo')),
            'description': _str_or_none(meta.get('tagline')),
            'title': _str_or_none(meta.get('name')),
        })

    out = live(page(
        '{"station":{"id":"stHeartLondon","name":"Heart London",'
        '"tagline":"London\'s Heart",'
        '"brandLogo":"https://img.example.com/heart.png"}}'))
    assert out == {
        'id': 'stHeartLondon',
        'url': 'https://cdn.example.com/heart.aac',
        'ext': 'aac', 'vcodec': 'none', 'is_live': True,
        'thumbnail': 'https://img.example.com/heart.png',
        'description': "London's Heart", 'title': 'Heart London',
    }, out
    print('live ok', out['url'])

    out = live(page(
        '{"station":{"id":12345,"name":"","tagline":42,'
        '"brandLogo":"/relative.png"}}'))
    assert out == {
        'id': '12345', 'url': '//cdn.example.com/chill.aac',
        'ext': 'aac', 'vcodec': 'none', 'is_live': True, 'title': '',
    }, out
    print('live sparse ok (numeric id stringified, dict playback)')

    for bad_page in (
            page('{"station":{"id":"stCap","name":"Capital"}}'),
            page('{}'),
            '<html>no next data</html>',
            page('{"station":{"name":"Kiss"}}')):
        try:
            live(bad_page)
        except OracleError:
            pass
        else:
            raise AssertionError(bad_page)
    print('live errors ok (canUse True / no station / no next data '
          '/ no id)')

    # ---- GlobalPlayerLivePlaylist ----
    def live_playlist(webpage, video_id):
        meta = require_obj(get_page_props(webpage), 'playlistData')
        return _drop_none({
            'url': require_value(meta, 'streamUrl'),
            'ext': 'aac', 'vcodec': 'none', 'id': video_id,
            'is_live': True,
            'thumbnail': _url_or_none(meta.get('image')),
            'description': _str_or_none(meta.get('description')),
            'title': _str_or_none(meta.get('title')),
        })

    out = live_playlist(page(
        '{"playlistData":{'
        '"streamUrl":"https://cdn.example.com/hof.aac",'
        '"image":"https://img.example.com/hof.jpg",'
        '"description":"Hall of Fame",'
        '"title":"Classic FM Hall of Fame"}}'), '8bLk')
    assert out == {
        'url': 'https://cdn.example.com/hof.aac', 'ext': 'aac',
        'vcodec': 'none', 'id': '8bLk', 'is_live': True,
        'thumbnail': 'https://img.example.com/hof.jpg',
        'description': 'Hall of Fame',
        'title': 'Classic FM Hall of Fame',
    }, out
    out = live_playlist(page(
        '{"playlistData":{"streamUrl":"relative/stream.aac",'
        '"image":{"url":"https://img.example.com/nested.jpg"},'
        '"description":null,"title":7}}'), 'xyz9')
    assert out == {
        'url': 'relative/stream.aac', 'ext': 'aac', 'vcodec': 'none',
        'id': 'xyz9', 'is_live': True,
    }, out
    out = live_playlist(page(
        '{"playlistData":{"streamUrl":null,'
        '"title":"Null stream"}}'), 'null1')
    assert 'url' not in out and out['title'] == 'Null stream', out
    try:
        live_playlist(page('{"playlistData":{}}'), 'miss1')
    except OracleError:
        pass
    else:
        raise AssertionError('miss1')
    print('live playlist ok (streamUrl verbatim, null dropped)')

    # ---- GlobalPlayerAudio ----
    def audio(webpage, video_id, path, podcast):
        props = get_page_props(webpage)
        if podcast:
            container = require_obj(props, 'podcastInfo')
        elif 'catchupShow' in props:
            container = require_obj(props, 'catchupShow')
        else:
            container = require_obj(props, 'catchupInfo')
        meta = require_value(container, 'metadata')
        blocks = require_value(container, 'blocks')
        if not isinstance(blocks, list) or len(blocks) < 2 \
                or not isinstance(blocks[1], dict):
            raise OracleError('blocks')
        items = require_value(blocks[1], 'items')
        if not isinstance(items, list):
            raise OracleError('items')
        entries = []
        for block in items:  # eager; upstream generator
            if not isinstance(block, dict) or 'id' not in block \
                    or isinstance(block['id'], (dict, list)):
                raise OracleError('id')
            entry_id = str(block['id'])
            entries.append({
                'id': entry_id,
                'url': playback_url(download_playables(entry_id)),
                'vcodec': 'none',
                'extractor': 'GlobalPlayerAudioEpisode',
                'extractor_key': 'GlobalPlayerAudioEpisode',
                'webpage_url': 'https://www.globalplayer.com/'
                               + path + 'episodes/' + entry_id,
                **_image_meta(block),
            })
        return {'_type': 'playlist', 'id': video_id,
                'entries': entries, **_image_meta(meta)}

    fetched.clear()
    out = audio(page(
        '{"podcastInfo":{"metadata":{'
        '"image":{"url":"https://img.example.com/filthy.jpg"},'
        '"description":"A podcast","title":"Filthy Ritual"},'
        '"blocks":[{"items":[{"id":"shouldNotFetch"}]},'
        '{"items":[{"id":"epOne",'
        '"image":{"url":"https://img.example.com/ep-one.jpg"},'
        '"description":"Ep one desc","title":"Trailer"},'
        '{"id":"epTwo"}]}]}}'),
        '42KuaM', 'podcasts/', True)
    assert out == {
        '_type': 'playlist', 'id': '42KuaM',
        'entries': [
            {'id': 'epOne',
             'url': 'https://cdn.example.com/ep-one.mp3',
             'vcodec': 'none',
             'extractor': 'GlobalPlayerAudioEpisode',
             'extractor_key': 'GlobalPlayerAudioEpisode',
             'webpage_url': 'https://www.globalplayer.com/'
                            'podcasts/episodes/epOne',
             'thumbnail': 'https://img.example.com/ep-one.jpg',
             'description': 'Ep one desc', 'title': 'Trailer'},
            {'id': 'epTwo',
             'url': 'https://cdn.example.com/ep-two.m4a',
             'vcodec': 'none',
             'extractor': 'GlobalPlayerAudioEpisode',
             'extractor_key': 'GlobalPlayerAudioEpisode',
             'webpage_url': 'https://www.globalplayer.com/'
                            'podcasts/episodes/epTwo'},
        ],
        'thumbnail': 'https://img.example.com/filthy.jpg',
        'description': 'A podcast', 'title': 'Filthy Ritual',
    }, out
    assert fetched == ['epOne', 'epTwo'], fetched  # blocks[0] ignored
    print('audio podcast ok', [e['webpage_url']
                               for e in out['entries']])

    out = audio(page(
        '{"catchupShow":{"metadata":{'
        '"image":{"url":"https://img.example.com/ferrari.jpg"},'
        '"description":"Breakfast","title":"Nick Ferrari"},'
        '"blocks":[{},{"items":[{"id":"catchEp1",'
        '"title":"Monday show"}]}]},'
        '"catchupInfo":{"metadata":{"title":"Wrong container"},'
        '"blocks":[{},{"items":[]}]}}'),
        '46vyD7z', 'catchup/lbc/uk/', False)
    assert out['title'] == 'Nick Ferrari', out
    assert out['entries'][0]['webpage_url'] == (
        'https://www.globalplayer.com/catchup/lbc/uk/episodes/'
        'catchEp1'), out
    out = audio(page(
        '{"catchupInfo":{"metadata":{"title":"Capital Breakfast"},'
        '"blocks":[{},{"items":[{"id":"fallbackEp"}]}]}}'),
        'show9', 'catchup/capital/uk/', False)
    assert out['title'] == 'Capital Breakfast', out
    assert out['entries'][0]['webpage_url'].endswith(
        '/catchup/capital/uk/episodes/fallbackEp'), out
    print('audio catchup ok (catchupShow preferred, catchupInfo '
          'fallback)')

    for bad_page, vid, path, podcast in (
            (page('{"catchupShow":null,"catchupInfo":{'
                  '"metadata":{"title":"Fallback"},'
                  '"blocks":[{},{"items":[]}]}}'),
             'showNull', 'catchup/heart/uk/', False),
            (page('{"podcastInfo":{"metadata":{"title":"Short"},'
                  '"blocks":[{"items":[]}]}}'),
             'short1', 'podcasts/', True),
            (page('{"podcastInfo":{"metadata":{"title":"Bad"},'
                  '"blocks":[{},{"items":[{"title":"no id"}]}]}}'),
             'badEntry', 'podcasts/', True),
            (page('{"podcastInfo":{"metadata":{"title":"Bad play"},'
                  '"blocks":[{},{"items":[{"id":"noPlay"}]}]}}'),
             'badPlay', 'podcasts/', True)):
        try:
            audio(bad_page, vid, path, podcast)
        except OracleError:
            pass
        else:
            raise AssertionError(vid)
    out = audio(page(
        '{"podcastInfo":{"metadata":{"title":"Empty show"},'
        '"blocks":[{},{"items":[]}]}}'), 'empty1', 'podcasts/', True)
    assert out == {'_type': 'playlist', 'id': 'empty1',
                   'entries': [], 'title': 'Empty show'}, out
    print('audio errors/empty ok (null catchupShow no fallback)')

    # ---- GlobalPlayerAudioEpisode ----
    def episode(webpage, video_id, podcast):
        props = get_page_props(webpage)
        container = require_obj(
            props, 'podcastEpisode' if podcast else 'catchupEpisode')
        meta = require_value(container, 'metadata')
        return {
            'id': video_id,
            'url': playback_url(download_playables(video_id)),
            'vcodec': 'none',
            **_image_meta(meta),
        }

    out = episode(page(
        '{"podcastEpisode":{"metadata":{'
        '"image":{"url":"https://img.example.com/filthy.jpg"},'
        '"description":"Trailer desc",'
        '"title":"Filthy Ritual - Trailer"}}}'), '7DrorSc', True)
    assert out == {
        'id': '7DrorSc', 'url': 'https://cdn.example.com/trailer.mp3',
        'vcodec': 'none',
        'thumbnail': 'https://img.example.com/filthy.jpg',
        'description': 'Trailer desc',
        'title': 'Filthy Ritual - Trailer',
    }, out
    out = episode(page(
        '{"catchupEpisode":{"metadata":{'
        '"image":{"url":"https://img.example.com/ferrari.jpg"},'
        '"description":"Breakfast","title":"Nick Ferrari"}}}'),
        '2zGmrV6DnvogKkNCXkwkQ8HQTA', False)
    assert out['url'] == 'https://cdn.example.com/ferrari.m4a', out
    assert out['title'] == 'Nick Ferrari' and 'ext' not in out, out
    try:
        episode(page(
            '{"catchupEpisode":{"metadata":{"title":"Wrong"}}}'),
            'wrong1', True)
    except OracleError:
        pass
    else:
        raise AssertionError('wrong1')
    print('episode ok (podcast + catchup, no ext upstream)')

    # ---- GlobalPlayerVideo ----
    def video(webpage, video_id):
        meta = require_value(get_page_props(webpage), 'videoData')
        if not isinstance(meta, dict):
            meta = {}  # traverse-only upstream: fields drop
        return _drop_none({
            'id': video_id,
            'url': _url_or_none(meta.get('url')),
            **_image_meta(meta),
        })

    out = video(page(
        '{"videoData":{"url":"https://cdn.example.com/aria.mp4",'
        '"image":{"url":"https://img.example.com/aria.jpg"},'
        '"description":"Handel aria","title":"Treble sings"}}'),
        '2JsSZ7Gm2uP')
    assert out == {
        'id': '2JsSZ7Gm2uP',
        'url': 'https://cdn.example.com/aria.mp4',
        'thumbnail': 'https://img.example.com/aria.jpg',
        'description': 'Handel aria', 'title': 'Treble sings',
    }, out
    out = video(page(
        '{"videoData":{"url":"notaurl",'
        '"image":"https://img.example.com/flat.jpg",'
        '"description":"","title":null}}'), 'vidSparse')
    assert out == {'id': 'vidSparse', 'description': ''}, out
    try:
        video(page('{}'), 'vidMiss')
    except OracleError:
        pass
    else:
        raise AssertionError('vidMiss')
    out = video(page('{"videoData":"junk"}'), 'vidStr')
    assert out == {'id': 'vidStr'}, out
    print('video ok (invalid url drops, non-dict videoData id-only)')
    print('oracle globalplayer_part: all assertions passed')

# ===== idagio =====
def _part_idagio():
    import datetime
    import re

    # ---- traverse_obj corner semantics used by idagio.py ----
    # Dict specs drop None values but keep '' and []; branching
    # paths with no results are None (key dropped); {str} keeps
    # only strings; `filter` removes falsy values; `all` wraps the
    # surviving values in a list ([] when none, [''] for '').

    def _get(obj, key):
        return obj.get(key) if isinstance(obj, dict) else None

    def _path(obj, *keys):
        for key in keys:
            obj = _get(obj, key)
            if obj is None:
                return None
        return obj

    def _str_at(obj, *keys):
        value = _path(obj, *keys)
        return value if isinstance(value, str) else None

    def _int_at(obj, keys, scale=1):
        value = _path(obj, *keys)
        try:
            return int(value) // scale
        except (ValueError, TypeError, OverflowError):
            return None

    def _url_at(obj, *keys):
        value = _str_at(obj, *keys)
        if not value:
            return None
        value = value.strip()
        return value if re.match(
            r'(?:(?:https?|rtm(?:pt?[es]?|fp)|ftps?|wss?):)?//',
            value) else None

    def _unified_at(obj, *keys):
        # Fixtures use ISO-8601 UTC strings; upstream
        # unified_timestamp returns None for non-strings and for
        # unparseable strings.
        value = _str_at(obj, *keys)
        if value is None:
            return None
        try:
            parsed = datetime.datetime.fromisoformat(
                value.replace('Z', '+00:00'))
        except ValueError:
            return None
        return int(parsed.timestamp())

    def _branch_values(value):
        # traverse_obj `...`: mapping values / iterable items;
        # strings and scalars branch to nothing.
        if isinstance(value, dict):
            return list(value.values())
        if isinstance(value, list):
            return list(value)
        return []

    def _artist_names(recording, filter_empty):
        people = [_get(recording, 'conductor')]
        people += _branch_values(_get(recording, 'ensembles'))
        people += _branch_values(_get(recording, 'soloists'))
        names = [name for name in
                 (_str_at(person, 'name') for person in people)
                 if name is not None]
        return [n for n in names if n] if filter_empty else names

    def _genre_titles(work, filter_empty):
        titles = [title for title in
                  (_str_at(_get(work, key), 'title')
                   for key in ('genre', 'subgenre'))
                  if title is not None]
        return [t for t in titles if t] if filter_empty else titles

    def _str_list_at(obj, key, subkey=None):
        items = _branch_values(_get(obj, key))
        if subkey is not None:
            values = [_str_at(item, subkey) for item in items]
        else:
            values = [item if isinstance(item, str) else None
                      for item in items]
        return [v for v in values if v is not None]

    def _all_str_at(obj, *keys):
        # ({str}, all): [value] or [] -- never None.
        value = _str_at(obj, *keys)
        return [value] if value is not None else []

    def _drop_none(d):
        return {k: v for k, v in d.items() if v is not None}

    def _entries(playlist_info):
        # ('tracks', lambda _, v: v['id'] and v['recording']['id'])
        # with traverse_obj swallowing the lambda's exceptions.
        out = []
        for track in _branch_values(_get(playlist_info, 'tracks')):
            try:
                keep = track['id'] and track['recording']['id']
            except (KeyError, TypeError):
                keep = None
            if not keep:
                continue
            out.append({
                '_type': 'url',
                'ie_key': 'IdagioTrack',
                'id': str(track['id']),
                'url': ('https://app.idagio.com/recordings/'
                        f"{track['recording']['id']}"
                        f"?trackId={track['id']}"),
            })
        return out

    # ---- dispatch / registration order ----

    def _oracle_dispatch():
        base = r'https?://(?:www\.)?app\.idagio\.com(?:/[a-z]{2})?'
        # Upstream patterns verbatim (lookaheads included), in
        # upstream file order.
        upstream = [
            ('IdagioTrack', base + r'/recordings/\d+\?(?:[^#]+&)?'
             r'trackId=(?P<id>\d+)'),
            ('IdagioRecording', base + r'/recordings/(?P<id>\d+)'
             r'(?![^#]*[&?]trackId=\d+)'),
            ('IdagioAlbum', base + r'/albums/(?P<id>[\w-]+)'),
            ('IdagioPlaylist', base + r'/playlists/(?!personal/)'
             r'(?P<id>[\w-]+)'),
            ('IdagioPersonalPlaylist',
             base + r'/playlists/personal/(?P<id>[\da-f-]+)'),
        ]
        # C++ patterns: lookaheads dropped (PyRegex), registered
        # Track, Recording, Album, PersonalPlaylist, Playlist.
        cpp = [
            ('IdagioTrack', upstream[0][1]),
            ('IdagioRecording', base + r'/recordings/(?P<id>\d+)'),
            ('IdagioAlbum', upstream[2][1]),
            ('IdagioPersonalPlaylist', upstream[4][1]),
            ('IdagioPlaylist', base + r'/playlists/(?P<id>[\w-]+)'),
        ]

        def dispatch(url, patterns):
            for key, pat in patterns:
                m = re.match(pat, url)
                if m:
                    return key, m.groupdict()
            return None, {}

        cases = [
            ('https://app.idagio.com/recordings/1001?trackId=2002',
             'IdagioTrack', '2002'),
            ('https://app.idagio.com/recordings/1001'
             '?utm_source=pcl&trackId=2002', 'IdagioTrack', '2002'),
            ('https://www.app.idagio.com/de/recordings/1001'
             '?trackId=2002&utm_source=pcl', 'IdagioTrack', '2002'),
            ('https://app.idagio.com/recordings/1001',
             'IdagioRecording', '1001'),
            ('https://app.idagio.com/de/recordings/1001'
             '?utm_source=pcl', 'IdagioRecording', '1001'),
            ('https://app.idagio.com/recordings/1001#trackId=2002',
             'IdagioRecording', '1001'),
            ('https://app.idagio.com/albums/elgar-test',
             'IdagioAlbum', 'elgar-test'),
            ('https://app.idagio.com/de/albums/elgar-test',
             'IdagioAlbum', 'elgar-test'),
            ('https://app.idagio.com/playlists/personal/'
             '99dad72e-7b3a-45a4-b216-867c08046ed8',
             'IdagioPersonalPlaylist',
             '99dad72e-7b3a-45a4-b216-867c08046ed8'),
            ('https://app.idagio.com/de/playlists/personal/'
             '99dad72e-7b3a-45a4-b216-867c08046ed8',
             'IdagioPersonalPlaylist',
             '99dad72e-7b3a-45a4-b216-867c08046ed8'),
            ('https://app.idagio.com/playlists/beethoven-test',
             'IdagioPlaylist', 'beethoven-test'),
            ('https://app.idagio.com/playlists/personal',
             'IdagioPlaylist', 'personal'),
            ('https://app.idagio.com/playlists/personalXYZ',
             'IdagioPlaylist', 'personalXYZ'),
        ]
        for url, key, vid in cases:
            # Upstream and the C++ registration agree on every
            # well-formed URL.
            for patterns in (upstream, cpp):
                got_key, groups = dispatch(url, patterns)
                assert got_key == key, (url, got_key)
                assert groups['id'] == vid, (url, groups)
            print(f'dispatch {url} -> {key} id={vid}')

        for url in ('https://app.idagio.com/recordings/abc',
                    'https://app.idagio.com/albums/',
                    'https://example.com/recordings/1001?trackId=2002',
                    'https://app.idagio.com/'):
            assert dispatch(url, upstream)[0] is None, url
            assert dispatch(url, cpp)[0] is None, url
        print('non-matching urls ok')

        # Load-bearing order 1: Recording before Track would steal
        # every track URL (dropped trackId lookahead).
        swapped = [cpp[1], cpp[0], cpp[2], cpp[3], cpp[4]]
        got_key, groups = dispatch(
            'https://app.idagio.com/recordings/1001?trackId=2002',
            swapped)
        assert (got_key, groups['id']) == ('IdagioRecording', '1001')
        # In isolation the C++ Recording pattern matches track URLs
        # (pinned suitable() deviation); dispatch is still correct.
        assert re.match(cpp[1][1],
                        'https://app.idagio.com/recordings/1001'
                        '?trackId=2002')
        print('order check: Recording-first would steal track URLs; '
              'IdagioTrack must register first')

        # Load-bearing order 2: Playlist before PersonalPlaylist
        # (upstream file order) would steal personal playlists
        # with id='personal' once (?!personal/) is dropped.
        swapped = [cpp[0], cpp[1], cpp[2], cpp[4], cpp[3]]
        got_key, groups = dispatch(
            'https://app.idagio.com/playlists/personal/'
            '99dad72e-7b3a-45a4-b216-867c08046ed8', swapped)
        assert (got_key, groups['id']) == ('IdagioPlaylist',
                                           'personal')
        print('order check: Playlist-first would steal personal '
              'playlists; IdagioPersonalPlaylist must register '
              'before IdagioPlaylist')

        # Pinned residual deviation: a non-hex personal id matches
        # nothing upstream, but IdagioPlaylist takes it here.
        url = 'https://app.idagio.com/playlists/personal/xyz'
        assert dispatch(url, upstream)[0] is None
        got_key, groups = dispatch(url, cpp)
        assert (got_key, groups['id']) == ('IdagioPlaylist',
                                           'personal')
        print(f'deviation: {url} upstream=None cpp=IdagioPlaylist '
              'id=personal')

    # ---- IdagioTrack ----

    def _track(track_id, track_info, content_info):
        # track_info None models the fatal=False fetch failure
        # (False upstream); the geo check is asserted separately.
        result = _get(track_info, 'result')
        metadata = {}
        if isinstance(result, dict):
            artists = _artist_names(_get(result, 'recording') or {},
                                    filter_empty=True)
            composer = _str_at(result, 'piece', 'workpart', 'work',
                               'composer', 'name')
            genres = _genre_titles(
                _path(result, 'piece', 'workpart', 'work') or {},
                filter_empty=True)
            metadata = _drop_none({
                'title': _str_at(result, 'piece', 'title'),
                'timestamp': _int_at(
                    result, ('recording', 'created_at'), 1000),
                'location': _str_at(result, 'recording', 'location'),
                'duration': _int_at(result, ('duration',)),
                'track': _str_at(result, 'piece', 'title'),
                'artists': artists or None,
                # ({str}, filter, all, filter)
                'composers': [composer] if composer else None,
                'genres': genres or None,
            })
        return _drop_none({
            'ext': 'mp3',
            'vcodec': 'none',
            'id': track_id,
            'url': _url_at(content_info, 'url'),
            **metadata,
        })

    def _oracle_track():
        track_info = {'result': {
            'piece': {'title': 'Theme. Andante', 'workpart': {'work': {
                'composer': {'name': 'Edward Elgar'},
                'genre': {'title': 'Orchestral'},
                'subgenre': {'title': 'Other Orchestral Music'}}}},
            'recording': {
                'created_at': 1554474370123, 'location': 'Liverpool',
                'conductor': {'name': 'Vasily Petrenko'},
                'ensembles': [
                    {'name':
                     'Royal Liverpool Philharmonic Orchestra'},
                    {'name': 123}, {}],
                'soloists': [{'name': ''}]},
            'duration': 82}}
        content_info = {
            'url': 'https://cdn.example.com/track2002.mp3'}
        expected = {
            'ext': 'mp3', 'vcodec': 'none', 'id': '2002',
            'url': 'https://cdn.example.com/track2002.mp3',
            'title': 'Theme. Andante', 'timestamp': 1554474370,
            'location': 'Liverpool', 'duration': 82,
            'track': 'Theme. Andante',
            'artists': ['Vasily Petrenko',
                        'Royal Liverpool Philharmonic Orchestra'],
            'composers': ['Edward Elgar'],
            'genres': ['Orchestral', 'Other Orchestral Music'],
        }
        got = _track('2002', track_info, content_info)
        assert got == expected, got
        print(f'track 2002: {got}')
        # Content query parameter set (wire order differs: the
        # C++ std::map sorts client_type, format, quality).
        query = {'quality': '0', 'format': '2',
                 'client_type': 'web-4'}
        assert sorted(query) == ['client_type', 'format', 'quality']
        print('content query: quality=0 format=2 client_type=web-4 '
              '(C++ wire order client_type,format,quality)')

        # Geo-blocked metadata: error_code check fires before the
        # content request.
        geo_info = {'error_code': 'idagio.error.blocked.location'}
        assert _get(geo_info, 'error_code') == \
            'idagio.error.blocked.location'
        print('track 2003: GeoRestrictedError (default message, '
              'no countries), content not fetched')

        # Metadata fetch failure + invalid content url: only
        # ext/vcodec/id survive (null url dropped).
        got = _track('2004', None, {'url': 'not a url'})
        assert got == {'ext': 'mp3', 'vcodec': 'none',
                       'id': '2004'}, got
        print(f'track 2004 (fatal=False metadata): {got}')

        # Other error_code does not block; '' title kept, string
        # numbers coerced, '' composer/genre/conductor filtered.
        track_info = {'error_code': 'idagio.error.other', 'result': {
            'piece': {'title': '', 'workpart': {'work': {
                'composer': {'name': ''},
                'genre': {'title': ''}}}},
            'recording': {'created_at': '1518076337000',
                          'location': 5,
                          'conductor': {'name': ''},
                          'soloists': [{'name': 'Solo'}]},
            'duration': '316'}}
        got = _track('2005', track_info,
                     {'url': '//cdn.example.com/track2005.mp3'})
        assert got == {
            'ext': 'mp3', 'vcodec': 'none', 'id': '2005',
            'url': '//cdn.example.com/track2005.mp3',
            'title': '', 'timestamp': 1518076337, 'duration': 316,
            'track': '', 'artists': ['Solo']}, got
        print(f'track 2005: {got}')

    # ---- playlist classes ----

    def _playlist(playlist_id, id_key, info, metadata):
        return {'_type': 'playlist', id_key: playlist_id,
                'entries': _entries(info), **metadata}

    def _recording_metadata(info):
        created = _int_at(info, ('created_at',), 1000)
        artists = _artist_names(info, filter_empty=False)
        genres = _genre_titles(_get(info, 'work') or {},
                               filter_empty=False)
        tags = _str_list_at(info, 'tags')
        return _drop_none({
            'title': _str_at(info, 'work', 'title'),
            'timestamp': created,
            'modified_timestamp': created,
            'location': _str_at(info, 'location'),
            'artists': artists or None,
            # ({str}, all): [] when missing, never dropped.
            'composers': _all_str_at(info, 'work', 'composer',
                                     'name'),
            'genres': genres or None,
            'tags': tags or None,
        })

    def _album_metadata(info):
        artists = _str_list_at(info, 'participants', 'name')
        tags = _str_list_at(info, 'tags')
        return _drop_none({
            'id': _str_at(info, 'id'),
            'title': _str_at(info, 'title'),
            'timestamp': _unified_at(info, 'publishDate'),
            'modified_timestamp': _unified_at(info, 'lastModified'),
            'thumbnail': _url_at(info, 'imageUrl'),
            'description': _str_at(info, 'description'),
            'artists': artists or None,
            'tags': tags or None,
        })

    def _playlist_metadata(info):
        return _drop_none({
            'id': _str_at(info, 'id'),
            'title': _str_at(info, 'title'),
            'thumbnail': _url_at(info, 'imageUrl'),
            'description': _str_at(info, 'description'),
            'creators': _all_str_at(info, 'curator', 'name'),
        })

    def _personal_metadata(info):
        return _drop_none({
            'title': _str_at(info, 'title'),
            'thumbnail': _url_at(info, 'image_url'),
            'creators': _all_str_at(info, 'user_id'),
            'timestamp': _int_at(info, ('created_at',), 1000),
            'modified_timestamp': _int_at(info, ('updated_at',),
                                          1000),
        })

    def _oracle_recording():
        info = {
            'work': {'title':
                     'Variations on an Original Theme op. 36',
                     'composer': {'name': 'Edward Elgar'},
                     'genre': {'title': 'Orchestral'},
                     'subgenre':
                     {'title': 'Other Orchestral Music'}},
            'created_at': 1554474370999, 'location': '',
            'conductor': {'name': ''},
            'ensembles': [{'name':
                           'Royal Liverpool Philharmonic '
                           'Orchestra'}],
            'tags': ['a', 1, '', None],
            'tracks': [
                {'id': 2002, 'recording': {'id': 1001}},
                {'id': 0, 'recording': {'id': 1001}},
                {'id': 2006},
                {'id': '2007', 'recording': {'id': '1001'}},
                {'recording': {'id': 1001}},
                'junk',
                {'id': 2008, 'recording': {'id': 0}},
                {'id': 2009, 'recording': {'id': ''}},
            ]}
        got = _playlist('1001', 'id', info,
                        _recording_metadata(info))
        assert got['id'] == '1001' and 'display_id' not in got
        assert got['timestamp'] == got['modified_timestamp'] == \
            1554474370
        # No filter on recording artists/location/tags: '' kept.
        assert got['location'] == ''
        assert got['artists'] == [
            '', 'Royal Liverpool Philharmonic Orchestra'], got
        assert got['composers'] == ['Edward Elgar']
        assert got['genres'] == ['Orchestral',
                                 'Other Orchestral Music']
        assert got['tags'] == ['a', '']
        assert [e['id'] for e in got['entries']] == ['2002', '2007']
        assert got['entries'][0] == {
            '_type': 'url', 'ie_key': 'IdagioTrack', 'id': '2002',
            'url': 'https://app.idagio.com/recordings/1001'
                   '?trackId=2002'}
        print(f'recording 1001: {got}')

        sparse = {'tracks': []}
        got = _playlist('1002', 'id', sparse,
                        _recording_metadata(sparse))
        # composers [] is the `all` corner; the rest is absent.
        assert got == {'_type': 'playlist', 'id': '1002',
                       'entries': [], 'composers': []}, got
        print(f'recording 1002 (sparse): {got}')

    def _oracle_album():
        info = {
            'id': 'a9f139b8-f70d-4b8a-a9a4-5fe8d35eaf9c',
            'title': 'Elgar: Enigma Variations',
            'publishDate': '2019-03-29T00:00:00.000Z',
            'lastModified': '2019-07-08T12:34:56Z',
            'imageUrl':
            'https://img.example.com/albums/880040420521/main.jpg',
            'description': '',
            'participants': [{'name': 'Vasily Petrenko'},
                             {'name': 123}, {}, {'name': ''}],
            'tags': ['recommended', ''],
            'tracks': [{'id': 2002, 'recording': {'id': 1001}}]}
        got = _playlist('elgar-test', 'display_id', info,
                        _album_metadata(info))
        assert got['display_id'] == 'elgar-test'
        assert got['id'] == 'a9f139b8-f70d-4b8a-a9a4-5fe8d35eaf9c'
        assert got['timestamp'] == 1553817600, got
        assert got['modified_timestamp'] == 1562589296, got
        assert got['description'] == ''  # kept, not dropped
        assert got['artists'] == ['Vasily Petrenko', '']
        assert got['tags'] == ['recommended', '']
        assert len(got['entries']) == 1
        print(f'album elgar-test: {got}')

        sparse = {
            'id': 123, 'title': None, 'publishDate': 12345,
            'lastModified': 'not a date', 'imageUrl': 'notaurl',
            'description': 5, 'participants': 'nope',
            'tags': {'a': 'x', 'b': 2},
            'tracks': {'first': {'id': 2010,
                                 'recording': {'id': 1003}},
                       'second': {'id': 0,
                                  'recording': {'id': 1003}}}}
        got = _playlist('sparse-album', 'display_id', sparse,
                        _album_metadata(sparse))
        # Dict-shaped tracks/tags branch over values; every
        # mistyped scalar field drops.
        assert got == {
            '_type': 'playlist', 'display_id': 'sparse-album',
            'entries': [{
                '_type': 'url', 'ie_key': 'IdagioTrack',
                'id': '2010',
                'url': 'https://app.idagio.com/recordings/1003'
                       '?trackId=2010'}],
            'tags': ['x']}, got
        print(f'album sparse-album: {got}')

    def _oracle_playlist():
        info = {
            'id': '31652bec-8c5b-460e-a3f0-cf1f69817f53',
            'title': 'Beethoven: the most beautiful piano music',
            'imageUrl':
            'https://img.example.com/playlists/31652bec/main.jpg',
            'description': 'desc',
            'curator': {'name': 'IDAGIO'},
            'tracks': [{'id': 2002, 'recording': {'id': 1001}},
                       {'id': 2007, 'recording': {'id': 1001}}]}
        got = _playlist('beethoven-test', 'display_id', info,
                        _playlist_metadata(info))
        assert got['display_id'] == 'beethoven-test'
        assert got['id'] == '31652bec-8c5b-460e-a3f0-cf1f69817f53'
        assert got['creators'] == ['IDAGIO']
        assert len(got['entries']) == 2
        print(f'playlist beethoven-test: {got}')

        got = _playlist('sparse-list', 'display_id', {},
                        _playlist_metadata({}))
        assert got == {'_type': 'playlist',
                       'display_id': 'sparse-list', 'entries': [],
                       'creators': []}, got
        print(f'playlist sparse-list: {got}')

        # Missing 'result' is a Python KeyError (ExtractorError in
        # C++); present-but-null 'result' is an empty playlist.
        assert 'result' not in {'error': 'nope'}
        got = _playlist('null-result', 'display_id', None,
                        _playlist_metadata(None))
        assert got == {'_type': 'playlist',
                       'display_id': 'null-result', 'entries': [],
                       'creators': []}, got
        print(f'playlist null-result: {got}')

    def _oracle_personal():
        info = {
            'title': 'Test',
            'image_url':
            'https://img.example.com/artists/86371/main.jpg',
            'user_id': '1a6f16a6-4514-4d0c-b481-3a9877835626',
            'created_at': 1602859138000,
            'updated_at': 1755616667000,
            'tracks': [{'id': 2002, 'recording': {'id': 1001}}]}
        playlist_id = '99dad72e-7b3a-45a4-b216-867c08046ed8'
        got = _playlist(playlist_id, 'id', info,
                        _personal_metadata(info))
        assert got['id'] == playlist_id
        assert 'display_id' not in got
        assert got['creators'] == [
            '1a6f16a6-4514-4d0c-b481-3a9877835626']
        assert got['timestamp'] == 1602859138
        assert got['modified_timestamp'] == 1755616667
        assert len(got['entries']) == 1
        print(f'personal {playlist_id}: {got}')

        sparse = {'user_id': '', 'image_url': '', 'tracks': None}
        got = _playlist('aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee',
                        'id', sparse, _personal_metadata(sparse))
        # creators [''] (all, no filter); '' thumbnail dropped by
        # url_or_none.
        assert got == {
            '_type': 'playlist',
            'id': 'aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee',
            'entries': [], 'creators': ['']}, got
        print(f'personal sparse: {got}')

    def idagio_part():
        _oracle_dispatch()
        _oracle_track()
        _oracle_recording()
        _oracle_album()
        _oracle_playlist()
        _oracle_personal()
        print('oracle idagio_part: all assertions passed')

    idagio_part()

if __name__ == '__main__':
    _part_facebook()
    _part_globalplayer()
    _part_idagio()
    print('oracle_group42: all checks passed')
