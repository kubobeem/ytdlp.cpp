"""Oracle for group40 (radiofrance.py + tencent.py + espn.py).

Plain-Python replication of key transformations, same canned
fixtures as tests/test_extractors_group40.cpp. No upstream import,
no network. Each site part runs in its own function scope (helper
names collide). Usage: python3 scripts/oracle_group40.py
"""

# ===== radiofrance =====
def _part_radiofrance():
    """Oracle for group40 radiofrance.py portion of ytdlp.cpp.

    Plain-Python replication of key transformations in
    group40_draft_radiofrance.cpp / upstream radiofrance.py
    (RadioFrance, FranceCulture, RadioFranceLive, RadioFrancePodcast,
    RadioFranceProfile, RadioFranceProgramSchedule +
    RadioFranceBaseIE / RadioFrancePlaylistBaseIE), using the same
    canned fixtures as group40_draft_radiofrance_test.cpp. No upstream
    import, no network.
    Usage: python3 group40_draft_radiofrance_oracle.py
    Prints the expected values the C++ tests assert, and self-checks
    the registration-order claim (suitable() is not virtual in C++;
    radiofrance.py has no lookaround / suitable() override, but a
    single-segment podcasts/<slug>-<6+ digits> URL matches both
    FranceCulture and RadioFrancePodcast, so FranceCulture must
    register first).
    """

    import datetime
    import re
    import urllib.parse


    def _drop_none(d):
        return {k: v for k, v in d.items() if v is not None}


    def _join_nonempty(*values, delim="-"):
        return delim.join(map(str, filter(None, values)))


    def _int_or_none(v):
        try:
            return int(v)
        except (ValueError, TypeError, OverflowError):
            return None


    def _oracle_dispatch():
        stations = "franceculture|franceinfo|franceinter|francemusique|fip|mouv"
        base = r"https?://(?:www\.)?radiofrance\.fr"
        # Flattened (?x) patterns, upstream file order.
        patterns = [
            ("RadioFrance",
             r"https?://maison\.radiofrance\.fr/radiovisions/(?P<id>[^?#]+)"),
            ("FranceCulture",
             base + r"/(?:" + stations +
             r")/podcasts/(?:[^?#]+/)?(?P<display_id>[^?#]+)"
             r"-(?P<id>\d{6,})(?:$|[?#])"),
            ("RadioFranceLive",
             base + r"/(?P<id>" + stations +
             r")/?(?P<substation_id>radio-[\w-]+)?(?:[#?]|$)"),
            ("RadioFrancePodcast",
             base + r"/(?:" + stations +
             r")/podcasts/(?P<id>[\w-]+)/?(?:[?#]|$)"),
            ("RadioFranceProfile", base + r"/personnes/(?P<id>[\w-]+)"),
            ("RadioFranceProgramSchedule",
             base + r"/(?P<station>" + stations + r")/grille-programmes"),
        ]

        def dispatch(url, order=patterns):
            for key, pat in order:
                m = re.match(pat, url)
                if m:
                    return key, m.groupdict()
            return None, {}

        cases = [
            ("http://maison.radiofrance.fr/radiovisions/one-one",
             "RadioFrance", "one-one"),
            ("https://www.radiofrance.fr/franceculture/podcasts/"
             "science-en-questions/la-physique-8440487",
             "FranceCulture", "8440487"),
            ("https://www.radiofrance.fr/franceinter/podcasts/show-123456",
             "FranceCulture", "123456"),
            ("https://www.radiofrance.fr/franceinter/podcasts/le-7-9",
             "RadioFrancePodcast", "le-7-9"),
            ("https://www.radiofrance.fr/franceinter/",
             "RadioFranceLive", "franceinter"),
            ("https://www.radiofrance.fr/franceculture",
             "RadioFranceLive", "franceculture"),
            ("https://www.radiofrance.fr/mouv/radio-musique-kids-family",
             "RadioFranceLive", "mouv"),
            ("https://www.radiofrance.fr/personnes/thomas-pesquet?p=3",
             "RadioFranceProfile", "thomas-pesquet"),
        ]
        for url, key, vid in cases:
            got_key, groups = dispatch(url)
            assert got_key == key, (url, got_key)
            assert groups["id"] == vid, (url, groups)
            print(f"dispatch {url} -> {key} id={vid}")

        key, groups = dispatch(
            "https://www.radiofrance.fr/mouv/radio-musique-kids-family")
        assert groups == {"id": "mouv",
                          "substation_id": "radio-musique-kids-family"}
        key, groups = dispatch(
            "https://www.radiofrance.fr/franceinter/grille-programmes"
            "?date=17-02-2023")
        assert key == "RadioFranceProgramSchedule"
        assert groups == {"station": "franceinter"}
        _, groups = dispatch(
            "https://www.radiofrance.fr/franceculture/podcasts/"
            "science-en-questions/la-physique-8440487")
        assert groups["display_id"] == "la-physique"
        print("live/schedule/franceculture groups ok")

        assert dispatch(
            "https://www.radiofrance.fr/fip/podcasts/x-123456/extra"
        )[0] is None
        assert dispatch(
            "https://www.radiofrance.fr/mouv/radio-foo/bar")[0] is None
        assert dispatch("https://example.com/franceinter/")[0] is None
        print("non-matching urls ok")

        # Load-bearing order: RadioFrancePodcast before FranceCulture
        # would steal single-segment slug-<digits> episode URLs.
        swapped = [patterns[0], patterns[3], patterns[2], patterns[1],
                   patterns[4], patterns[5]]
        got_key, _ = dispatch(
            "https://www.radiofrance.fr/franceinter/podcasts/show-123456",
            swapped)
        assert got_key == "RadioFrancePodcast", got_key
        print("order check: Podcast-first would steal slug-<digits> "
              "episode URLs; FranceCulture must register first")


    def _maison(webpage, video_id):
        def html_rx(pat, fatal=True):
            m = re.search(pat, webpage)
            if not m:
                if fatal:
                    raise AssertionError(pat)
                return None
            return m.group(1)

        formats_str = html_rx(
            r'class="jp-jplayer[^"]*" data-source="([^"]+)">')
        return _drop_none({
            "id": video_id,
            "title": html_rx(r"<h1>(.*?)</h1>"),
            "formats": [
                {"format_id": fm[0], "url": fm[1], "vcodec": "none",
                 "quality": i}
                for i, fm in enumerate(
                    re.findall(r"([a-z0-9]+)\s*:\s*'([^']+)'", formats_str))
            ],
            "description": html_rx(
                r'<div class="bloc_page_wrapper"><div class="text">'
                r"(.*?)</div>", fatal=False),
            "uploader": html_rx(
                r'<div class="credit">&nbsp;&nbsp;&copy;&nbsp;(.*?)</div>',
                fatal=False),
        })


    def _oracle_maison():
        page = (
            "<html><h1>One to one</h1>"
            '<div class="bloc_page_wrapper"><div class="text">'
            "Desc text</div></div>"
            '<div class="credit">&nbsp;&nbsp;&copy;&nbsp;Thomas H</div>'
            '<div class="jp-jplayer audio" '
            "data-source=\"ogg: 'https://cdn.example.com/a.ogg', "
            "mp3: 'https://cdn.example.com/a.mp3'\"></div></html>")
        out = _maison(page, "one-one")
        assert out == {
            "id": "one-one", "title": "One to one",
            "formats": [
                {"format_id": "ogg", "url": "https://cdn.example.com/a.ogg",
                 "vcodec": "none", "quality": 0},
                {"format_id": "mp3", "url": "https://cdn.example.com/a.mp3",
                 "vcodec": "none", "quality": 1},
            ],
            "description": "Desc text", "uploader": "Thomas H",
        }, out
        sparse = _maison(
            "<h1>Sparse</h1>"
            '<div class="jp-jplayer" '
            "data-source=\"mp3: 'https://cdn.example.com/s.mp3'\"></div>",
            "sparse")
        assert "description" not in sparse and "uploader" not in sparse
        assert len(sparse["formats"]) == 1
        print("maison ok", out["formats"])


    def _france_culture(video_data, title, description, thumbnail,
                        uploader, date_published, video_id, display_id):
        if video_data.get("contentUrl") is None:
            raise AssertionError("contentUrl")  # ExtractorError in C++
        duration = None
        if video_data.get("duration") == "45:50":
            duration = 45 * 60 + 50  # parse_duration
        upload_date = None
        if date_published:
            upload_date = date_published[:10].replace("-", "")
        return _drop_none({
            "id": video_id,
            "display_id": display_id,
            "url": video_data["contentUrl"],
            "vcodec": "none" if video_data.get("encodingFormat") == "mp3"
                      else None,
            "duration": duration,
            "title": title,
            "description": description,
            "thumbnail": thumbnail,
            "uploader": uploader,
            "upload_date": upload_date,
        })


    def _oracle_france_culture():
        out = _france_culture(
            {"contentUrl": "https://cdn.example.com/ep.mp3",
             "encodingFormat": "mp3", "duration": "45:50"},
            "Episode title", "Meta desc",
            "https://img.example.com/fc.jpg", "Jane Doe",
            "2022-05-14T10:00:00+02:00", "8440487", "la-physique")
        assert out["duration"] == 2750
        assert out["vcodec"] == "none"
        assert out["upload_date"] == "20220514"
        sparse = _france_culture(
            {"contentUrl": "https://cdn.example.com/ep.aac",
             "encodingFormat": "aac"},
            "OG title", None, None, None, None, "1234567", "show")
        assert sparse == {
            "id": "1234567", "display_id": "show",
            "url": "https://cdn.example.com/ep.aac", "title": "OG title",
        }, sparse
        print("franceculture ok", out)


    def _live(api_response, station_id, substation_id=None,
              hls_format_count=0):
        def collect(sources):
            return [s for s in (sources or [])
                    if isinstance(s, dict) and s.get("url")]

        sources = collect(
            ((api_response.get("now") or {}).get("media") or {})
            .get("sources"))
        if not sources:
            sources = collect(
                (api_response.get("media") or {}).get("sources"))
        formats = []
        for src in sources:
            if src.get("format") == "hls":
                # _extract_m3u8_formats_and_subtitles(fatal=False):
                # the canned master expands to hls_format_count, an
                # unserved manifest to 0.
                formats.extend(
                    [{"url": f"hls-variant-{i}"}
                     for i in range(hls_format_count
                                    if "master" in src["url"] else 0)])
            else:
                formats.append(_drop_none(
                    {"url": src["url"], "abr": src.get("bitrate")}))
        legend = (api_response.get("visual") or {}).get("legend")
        now = api_response.get("now") or {}
        title = legend or _join_nonempty(
            (now.get("firstLine") or {}).get("title"),
            (now.get("secondLine") or {}).get("title"), delim=" - ")
        return {
            "id": _join_nonempty(station_id, substation_id),
            "title": title,
            "formats": formats,
            "subtitles": {},
            "is_live": True,
        }


    def _oracle_live():
        out = _live(
            {"now": {"media": {"sources": [
                {"url": "https://cdn.example.com/live/master.m3u8",
                 "format": "hls"},
                {"url": "https://cdn.example.com/live/bad.m3u8",
                 "format": "hls"},
                {"url": "https://cdn.example.com/live.aac", "bitrate": 128},
                {"format": "hls"},
                {"url": ""},
            ]}},
             "visual": {"legend": "France Inter live"}},
            "franceinter", hls_format_count=2)
        assert out["title"] == "France Inter live"
        assert len(out["formats"]) == 3, out
        assert out["formats"][2] == {
            "url": "https://cdn.example.com/live.aac", "abr": 128}

        joined = _live(
            {"media": {"sources": [
                {"url": "https://cdn.example.com/fc.aac", "bitrate": 64}]},
             "now": {"firstLine": {"title": "First"},
                     "secondLine": {"title": "Second"}}},
            "franceculture")
        assert joined["title"] == "First - Second"
        assert joined["formats"] == [
            {"url": "https://cdn.example.com/fc.aac", "abr": 64}]

        empty = _live({}, "fip")
        assert empty == {"id": "fip", "title": "", "formats": [],
                         "subtitles": {}, "is_live": True}

        kids = _live(
            {"media": {"sources": [
                {"url": "https://cdn.example.com/kids.aac"},
                {"url": "https://cdn.example.com/kids2.aac",
                 "bitrate": "64"}]},
             "now": {"firstLine": {"title": "Kids show"}},
             "visual": {"legend": ""}},
            "mouv", "radio-musique-kids-family")
        assert kids["id"] == "mouv-radio-musique-kids-family"
        assert kids["title"] == "Kids show"
        assert kids["formats"] == [
            {"url": "https://cdn.example.com/kids.aac"},
            {"url": "https://cdn.example.com/kids2.aac", "abr": "64"},
        ]
        print("live ok", out["id"], len(out["formats"]), "formats")


    def _next_cursor(resp):
        # traverse_obj(resp, (('pagination', None), 'next'),
        # get_all=False): present-and-not-None/{} wins, even if falsy.
        for value in ((resp.get("pagination") or {}).get("next")
                      if isinstance(resp.get("pagination"), dict)
                      else None,
                      resp.get("next")):
            if value is not None and value != {}:
                return value
        return None


    def _playlist(metadata, display_id, metadata_key, pages,
                  profile=False):
        """pages: {cursor: response}; returns (result, cursors_used)."""
        content_id = metadata["id"]
        entries = []
        cursors_used = []
        resp = metadata[metadata_key]
        for page_num in range(2, 10000):
            for entry in resp["items"]:
                if not entry.get("path"):
                    continue  # skipped with warning in C++
                entries.append(_drop_none({
                    "_type": "url_transparent",
                    "url": f"https://www.radiofrance.fr/{entry['path']}",
                    "title": entry.get("title"),
                    "description": entry.get("standFirst"),
                    "timestamp": _int_or_none(entry.get("publishedDate")),
                    "thumbnail": (entry.get("visual") or {}).get("src"),
                }))
            cursor = _next_cursor(resp)
            if not cursor:
                break
            if page_num > 1000:  # safety cap, first page included
                break
            cursors_used.append(cursor)
            resp = dict(pages[cursor])
            if profile:
                # _call_api overwrites resp['next'].
                resp["next"] = (resp.get("pagination") or {}).get("next")
        extra = _drop_none({
            "title": metadata.get("title"),
            "description": metadata.get("standFirst"),
            "thumbnail": (metadata.get("visual") or {}).get("src"),
        })
        extra.update(_drop_none({
            "title": metadata.get("name"),
            "description": metadata.get("role"),
        }))
        result = {"_type": "playlist", "id": content_id,
                  "display_id": display_id, "entries": entries}
        result.update(extra)
        return result, cursors_used


    def _oracle_playlists():
        podcast_meta = {
            "id": "uuid-pod", "title": "Le billet",
            "standFirst": "Pod desc",
            "visual": {"src": "https://img.example.com/pod.jpg"},
            "expressions": {
                "items": [
                    {"path": "franceinfo/podcasts/le-billet-vert/"
                             "ep1-1234567",
                     "title": "Ep1", "standFirst": "D1",
                     "publishedDate": "1676635200",
                     "visual": {"src": "https://img.example.com/e1.jpg"}},
                    {"title": "No path"},
                    {"path": "franceinfo/podcasts/le-billet-vert/"
                             "ep3-1234569"},
                ],
                "pagination": {"next": "cursor2"},
            },
        }
        pages = {
            "cursor2": {
                "items": [{"path": "franceinfo/podcasts/le-billet-vert/"
                                   "ep4-1234570", "title": "Ep4"}],
                "next": "cursor3",
            },
            "cursor3": {
                "items": [{"path": "franceinfo/podcasts/le-billet-vert/"
                                   "ep5-1234571", "title": "Ep5"}],
                "pagination": {"next": None},
            },
        }
        out, cursors = _playlist(podcast_meta, "le-billet-vert",
                                 "expressions", pages)
        assert cursors == ["cursor2", "cursor3"]
        assert out["id"] == "uuid-pod"
        assert out["title"] == "Le billet"
        assert len(out["entries"]) == 4, out["entries"]
        assert out["entries"][0] == {
            "_type": "url_transparent",
            "url": "https://www.radiofrance.fr/franceinfo/podcasts/"
                   "le-billet-vert/ep1-1234567",
            "title": "Ep1", "description": "D1",
            "timestamp": 1676635200,
            "thumbnail": "https://img.example.com/e1.jpg",
        }
        assert "ie_key" not in out["entries"][0]
        assert out["entries"][3]["title"] == "Ep5"
        # Metadata query value is the URL path only.
        assert urllib.parse.urlparse(
            "https://www.radiofrance.fr/personnes/thomas-pesquet?p=3"
        ).path == "/personnes/thomas-pesquet"
        print("podcast ok", len(out["entries"]), "entries", cursors)

        # Pagination cap: always-next server stops at 1000 pages.
        loop_meta = {
            "id": "loop-id", "title": "Loop",
            "expressions": {
                "items": [{"path": "franceinfo/podcasts/loop-show/"
                                   "ep-1111111"}],
                "pagination": {"next": "again"},
            },
        }
        loop_pages = {"again": {
            "items": [{"path": "franceinfo/podcasts/loop-show/ep-1111111"}],
            "pagination": {"next": "again"}}}
        out, cursors = _playlist(loop_meta, "loop-show", "expressions",
                                 loop_pages)
        assert len(out["entries"]) == 1000
        assert len(cursors) == 999
        print("pagination cap ok", len(out["entries"]), "entries")

        profile_meta = {
            "id": "uuid-profile", "title": "Old title",
            "standFirst": "Old desc", "name": "Thomas Pesquet",
            "role": "Astronaute",
            "visual": {"src": "https://img.example.com/tp.jpg"},
            "documents": {
                "items": [{"path": "franceinter/podcasts/show/ep-2222222",
                           "title": "P1", "publishedDate": 1676635200}],
                "pagination": {"next": "pc2"},
            },
        }
        profile_pages = {"pc2": {
            "items": [{"path": "franceinter/podcasts/show/ep-3333333",
                       "title": "P2"}],
            "next": "pc3",  # overwritten by _call_api: must stop
        }}
        out, cursors = _playlist(profile_meta, "thomas-pesquet",
                                 "documents", profile_pages, profile=True)
        assert cursors == ["pc2"], cursors
        assert out["title"] == "Thomas Pesquet"  # name overrides title
        assert out["description"] == "Astronaute"  # role overrides
        assert len(out["entries"]) == 2
        print("profile ok", out["title"], len(out["entries"]), "entries")


    def _schedule(grid, station, webpage_url):
        date = grid.get("date")
        upload_date = None
        if isinstance(date, (int, float)):
            upload_date = datetime.datetime.fromtimestamp(
                date, datetime.timezone.utc).strftime("%Y%m%d")
        elif isinstance(date, str):
            try:
                upload_date = datetime.datetime.strptime(
                    date, "%Y%m%d").strftime("%Y%m%d")
            except ValueError:
                upload_date = None
        entries = []
        for entry in grid.get("steps") or []:
            if not isinstance(entry, dict):
                continue
            expr = entry.get("expression") or {}
            if not expr.get("path"):
                continue
            entries.append(_drop_none({
                "_type": "url_transparent",
                "ie_key": "FranceCulture",
                "url": urllib.parse.urljoin(
                    webpage_url, f"/{expr['path']}"),
                "title": expr.get("title"),
                "thumbnail": (expr.get("visual") or {}).get("src"),
                "timestamp": _int_or_none(entry.get("startTime")),
                "series_id": (entry.get("concept") or {}).get("id"),
                "series": (entry.get("concept") or {}).get("title"),
            }))
        return _drop_none({
            "_type": "playlist",
            "id": _join_nonempty(station, "program", upload_date),
            "upload_date": upload_date,
            "entries": entries,
        })


    def _extract_data(data_list, key):
        # traverse_obj(data, (..., 'data', key, {dict}), get_all=False)
        for item in data_list:
            if isinstance(item, dict):
                found = (item.get("data") or {}).get(key)
                if isinstance(found, dict):
                    return found
        return {}


    def _oracle_schedule():
        grid = _extract_data(
            [{"data": {"other": {}}},
             {"data": {"grid": {
                 "date": 1676635200,
                 "steps": [
                     {"expression": {
                         "path": "franceinter/podcasts/le-7-9/ep-1234567",
                         "title": "Morning",
                         "visual": {"src":
                                    "https://img.example.com/m.jpg"}},
                      "startTime": "1676611800",
                      "concept": {"id": "concept-1", "title": "Le 7-9"}},
                     {"expression": {"title": "No path"}},
                     "junk",
                     {"expression": {
                         "path": "franceinter/podcasts/show/ep2-7654321"}},
                 ]}}},
             {"data": {"grid": {"date": 0, "steps": []}}}],
            "grid")
        out = _schedule(
            grid, "franceinter",
            "https://www.radiofrance.fr/franceinter/grille-programmes"
            "?date=17-02-2023")
        assert out["id"] == "franceinter-program-20230217", out
        assert out["upload_date"] == "20230217"
        assert len(out["entries"]) == 2
        assert out["entries"][0] == {
            "_type": "url_transparent", "ie_key": "FranceCulture",
            "url": "https://www.radiofrance.fr/franceinter/podcasts/"
                   "le-7-9/ep-1234567",
            "title": "Morning",
            "thumbnail": "https://img.example.com/m.jpg",
            "timestamp": 1676611800,
            "series_id": "concept-1", "series": "Le 7-9",
        }
        empty = _schedule({"steps": []}, "mouv",
                          "https://www.radiofrance.fr/mouv/"
                          "grille-programmes")
        assert empty == {"_type": "playlist", "id": "mouv-program",
                         "entries": []}
        assert _extract_data([{"data": {"other": {}}}], "grid") == {}
        print("schedule ok", out["id"], len(out["entries"]), "entries")


    def radiofrance_oracle():
        _oracle_dispatch()
        _oracle_maison()
        _oracle_france_culture()
        _oracle_live()
        _oracle_playlists()
        _oracle_schedule()
        print("radiofrance oracle: all checks passed")
    radiofrance_oracle()

# ===== tencent =====
def _part_tencent():
    """Oracle for group40 tencent.py portion of ytdlp.cpp.

    Plain-Python replication of key transformations in
    group40_draft_tencent.cpp / upstream tencent.py (VQQVideo, VQQSeries,
    WeTvEpisode, WeTvSeries, IflixEpisode, IflixSeries + TencentBase /
    VQQBase / WeTvBase / IflixBase), using the same canned fixtures as
    group40_draft_tencent_test.cpp. No upstream import, no network.
    Usage: python3 group40_draft_tencent_oracle.py
    Prints the expected values the C++ tests assert, and self-checks the
    registration-order claim (patterns are disjoint) and the cKey
    payload shape (placeholder AES key/IV, no real secret).
    """

    import re
    import urllib.parse


    def _oracle_dispatch():
        # Patterns as ported ((?:[?#]|$) -> (?:$|[?#])), registration
        # order = upstream file order.
        patterns = [
            ('VQQVideo',
             r'https?://v\.qq\.com/x/(?:page|cover/(?P<series_id>\w+))'
             r'/(?P<id>\w+)'),
            ('VQQSeries',
             r'https?://v\.qq\.com/x/cover/(?P<id>\w+)\.html/?(?:$|[?#])'),
            ('WeTvEpisode',
             r'https?://(?:www\.)?wetv\.vip/(?:[^?#]+/)?play'
             r'/(?P<series_id>\w+)(?:-[^?#]+)?/(?P<id>\w+)(?:-[^?#]+)?'),
            ('WeTvSeries',
             r'https?://(?:www\.)?wetv\.vip/(?:[^?#]+/)?play'
             r'/(?P<id>\w+)(?:-[^/?#]+)?/?(?:$|[?#])'),
            ('IflixEpisode',
             r'https?://(?:www\.)?iflix\.com/(?:[^?#]+/)?play'
             r'/(?P<series_id>\w+)(?:-[^?#]+)?/(?P<id>\w+)(?:-[^?#]+)?'),
            ('IflixSeries',
             r'https?://(?:www\.)?iflix\.com/(?:[^?#]+/)?play'
             r'/(?P<id>\w+)(?:-[^/?#]+)?/?(?:$|[?#])'),
        ]

        def dispatch(url, order=patterns):
            for key, pat in order:
                m = re.match(pat, url)
                if m:
                    return key, m.groupdict()
            return None, {}

        cases = [
            ('https://v.qq.com/x/page/q326831cny0.html',
             'VQQVideo', 'q326831cny0'),
            ('https://v.qq.com/x/cover/7ce5noezvafma27/a00269ix3l8.html',
             'VQQVideo', 'a00269ix3l8'),
            ('https://v.qq.com/x/cover/7ce5noezvafma27.html',
             'VQQSeries', '7ce5noezvafma27'),
            ('https://v.qq.com/x/cover/7ce5noezvafma27.html?x=1',
             'VQQSeries', '7ce5noezvafma27'),
            ('https://wetv.vip/en/play/air11ooo2rdsdi3-Cute-Programmer'
             '/v0040pr89t9-EP1-Cute-Programmer',
             'WeTvEpisode', 'v0040pr89t9'),
            ('https://www.wetv.vip/play/u37kgfnfzs73kiu/p0039b9nvik',
             'WeTvEpisode', 'p0039b9nvik'),
            ('https://wetv.vip/play/air11ooo2rdsdi3-Cute-Programmer',
             'WeTvSeries', 'air11ooo2rdsdi3'),
            ('https://wetv.vip/en/play/u37kgfnfzs73kiu-You-Are-My-Glory',
             'WeTvSeries', 'u37kgfnfzs73kiu'),
            ('https://www.iflix.com/en/play/daijrxu03yypu0s/a0040kvgaza',
             'IflixEpisode', 'a0040kvgaza'),
            ('https://www.iflix.com/en/play/g21a6qk4u1s9x22-You-Are-My-Hero',
             'IflixSeries', 'g21a6qk4u1s9x22'),
            ('https://www.iflix.com/play/0s682hc45t0ohll',
             'IflixSeries', '0s682hc45t0ohll'),
        ]
        for url, key, vid in cases:
            got_key, groups = dispatch(url)
            assert got_key == key, (url, got_key)
            assert groups['id'] == vid, (url, groups)
            print(f'dispatch {url} -> {key} id={vid}')

        # Series-id groups where present.
        _, groups = dispatch(cases[1][0])
        assert groups['series_id'] == '7ce5noezvafma27'
        _, groups = dispatch(cases[0][0])
        assert groups['series_id'] is None
        _, groups = dispatch(cases[4][0])
        assert groups['series_id'] == 'air11ooo2rdsdi3'

        for url in ('https://v.qq.com/x/cover/abc123',
                    'https://v.qq.com/',
                    'https://wetv.vip/en/play/',
                    'https://example.com/en/play/a/b'):
            got_key, _ = dispatch(url)
            assert got_key is None, (url, got_key)
        print('dispatch negatives ok')

        # Order claim: patterns are disjoint (episode needs a second
        # segment, series is anchored after the first; hosts differ),
        # so reversing registration order dispatches identically.
        reversed_order = list(reversed(patterns))
        for url, key, _vid in cases:
            got_key, _ = dispatch(url, reversed_order)
            assert got_key == key, (url, got_key)
        print('order check: patterns disjoint, order not load-bearing; '
              'upstream order kept')


    def _get_clean_title(title):
        return re.sub(
            r'\s*[_\-]\s*(?:Watch online|Watch HD Video Online|WeTV|'
            r'腾讯视频|(?:高清)?1080P在线观看平台).*?$',
            '', title or '').strip() or None


    def _check_api_response(api_response):
        msg = api_response.get('msg')
        if api_response.get('code') != '0.0' and msg is not None:
            if msg in (
                '您所在区域暂无此内容版权（如设置VPN请关闭后重试）',
                'This content is not available in your area due to '
                'copyright restrictions. Please choose other videos.',
            ):
                return 'geo'
            return f'Tencent said: {msg}'
        return None


    def _determine_ext(url):
        path = urllib.parse.urlparse(url).path
        return path.rsplit('.', 1)[-1] if '.' in path.rsplit('/', 1)[-1] \
            else 'unknown_video'


    # Same getvinfo fixture shape as the C++ test (per-defn br).
    def _api_response(defn, vid='ep1'):
        if vid == 'noqual':
            fl = {'fi': []}
        else:
            fl = {'fi': [
                {'br': 'br-hd', 'name': 'hd', 'sname': 'HD',
                 'resolution': '1280x720', 'bandwidth': 2500000,
                 'audiobandwidth': 128000, 'vfps': 25, 'drm': 0},
                {'br': 'br-shd', 'name': 'shd', 'sname': 'SHD',
                 'resolution': '1920x1080', 'bandwidth': 5000000,
                 'audiobandwidth': 192000, 'vfps': 30, 'drm': 0},
                {'br': 'br-hdr10', 'name': 'hdr10', 'sname': 'HDR10',
                 'resolution': '3840x2160', 'bandwidth': 12000000,
                 'audiobandwidth': 256000, 'vfps': 60, 'drm': 1},
            ]}
        return {
            'code': '0.0',
            'fl': fl,
            'vl': {'vi': [{
                'br': f'br-{defn}', 'vw': 1920, 'vh': 1080,
                'fn': 'v.mp4', 'fvkey': 'KEY123',
                'ul': {'ui': [
                    {'url': 'https://cdn.example.com/hls/index.m3u8',
                     'hls': {'pt': '?pt=1'}},
                    {'url': 'https://cdn.example.com/dir/'},
                ]},
            }]},
            'sfl': {'fi': [
                {'lang': 'EN', 'url': 'https://cdn.example.com/subs/en.srt',
                 'captionType': 1},
                {'lang': 'zh', 'url': 'https://cdn.example.com/subs/zh.m3u8',
                 'captionType': 2},
            ]},
        }


    def _extract_video_formats_and_subtitles(api_response):
        # m3u8 branch represented by the single-variant fixture format.
        video_response = api_response['vl']['vi'][0]
        formats = []
        for video_format in video_response['ul']['ui']:
            if video_format.get('hls') or \
                    _determine_ext(video_format['url']) == 'm3u8':
                pt = (video_format.get('hls') or {}).get('pt', '')
                assert video_format['url'] + pt == \
                    'https://cdn.example.com/hls/index.m3u8?pt=1'
                formats.append({'url': 'https://cdn.example.com/hls/'
                                       'v1080.m3u8', 'ext': 'mp4'})
            else:
                formats.append({
                    'url': f'{video_format["url"]}{video_response["fn"]}'
                           f'?vkey={video_response["fvkey"]}',
                    'ext': 'mp4',
                })
        identifier = video_response.get('br')
        format_response = next(
            (v for v in api_response['fl']['fi'] if v['br'] == identifier),
            {})
        common_info = {
            'width': video_response.get('vw'),
            'height': video_response.get('vh'),
            'abr': (format_response.get('audiobandwidth') or 0) / 1000
                   if format_response.get('audiobandwidth') is not None
                   else None,
            'vbr': (format_response.get('bandwidth') or 0) / 1000
                   if format_response.get('bandwidth') is not None
                   else None,
            'fps': format_response.get('vfps'),
            'format': format_response.get('sname'),
            'format_id': format_response.get('name'),
            'format_note': format_response.get('resolution'),
            'dynamic_range': {'hdr10': 'hdr10'}.get(
                format_response.get('name'), 'sdr'),
            'has_drm': format_response.get('drm', 0) != 0,
        }
        for f in formats:
            f.update({k: v for k, v in common_info.items() if v is not None})
        return formats


    def _extract_video_native_subtitles(api_response):
        subtitles = {}
        for subtitle in (api_response.get('sfl') or {}).get('fi') or ():
            subtitles.setdefault(subtitle['lang'].lower(), []).append({
                'url': subtitle['url'],
                'ext': 'srt' if subtitle.get('captionType') == 1 else 'vtt',
                'protocol': 'm3u8_native'
                            if _determine_ext(subtitle['url']) == 'm3u8'
                            else 'http',
            })
        return subtitles


    def _oracle_formats():
        # Quality fan-out: hd first, then every fl.fi name not in
        # (ld, sd, hd); empty fl.fi falls back to ('shd', 'fhd').
        first = _api_response('hd')
        qualities = [e['name'] for e in first['fl']['fi']] or ('shd', 'fhd')
        requested = ['hd'] + [q for q in qualities
                              if q not in ('ld', 'sd', 'hd')]
        assert requested == ['hd', 'shd', 'hdr10'], requested
        print(f'quality requests: {requested} '
              '(spcaptiontype 0, then 1/1)')

        formats = []
        for defn in requested:
            formats.extend(
                _extract_video_formats_and_subtitles(_api_response(defn)))
        assert len(formats) == 6
        f0, f1, f4 = formats[0], formats[1], formats[4]
        assert f0['format_id'] == 'hd' and f0['format'] == 'HD'
        assert f0['format_note'] == '1280x720'
        assert (f0['width'], f0['height']) == (1920, 1080)
        assert f0['vbr'] == 2500.0 and f0['abr'] == 128.0
        assert f0['fps'] == 25
        assert f0['dynamic_range'] == 'sdr' and f0['has_drm'] is False
        assert f1['url'] == 'https://cdn.example.com/dir/v.mp4?vkey=KEY123'
        assert f1['ext'] == 'mp4'
        assert f4['format_id'] == 'hdr10'
        assert f4['dynamic_range'] == 'hdr10' and f4['has_drm'] is True
        assert f4['vbr'] == 12000.0
        print(f'formats: 6 total, f0={f0["format_id"]} '
              f'vbr={f0["vbr"]} abr={f0["abr"]}, '
              f'f4={f4["format_id"]} drm={f4["has_drm"]}')

        subs = _extract_video_native_subtitles(first)
        assert subs['en'] == [{'url': 'https://cdn.example.com/subs/en.srt',
                               'ext': 'srt', 'protocol': 'http'}]
        assert subs['zh'] == [{'url': 'https://cdn.example.com/subs/zh.m3u8',
                               'ext': 'vtt', 'protocol': 'm3u8_native'}]
        print(f'native subtitles: {subs}')

        # Fallback qualities + no matching fl.fi entry.
        first = _api_response('hd', vid='noqual')
        qualities = [e['name'] for e in first['fl']['fi']] or ('shd', 'fhd')
        requested = ['hd'] + [q for q in qualities
                              if q not in ('ld', 'sd', 'hd')]
        assert requested == ['hd', 'shd', 'fhd'], requested
        formats = _extract_video_formats_and_subtitles(first)
        assert 'format_id' not in formats[0]
        assert formats[0]['dynamic_range'] == 'sdr'
        assert formats[0]['has_drm'] is False
        assert formats[0]['width'] == 1920
        print(f'fallback quality requests: {requested}; '
              'format_id dropped, sdr/no-drm defaults kept')


    def _oracle_titles_and_errors():
        cases = [
            ('My Show - 腾讯视频', 'My Show'),
            ('Pinia Only - Watch online', 'Pinia Only'),
            ('EP1: Wetv Series - WeTV', 'EP1: Wetv Series'),
            ('Wetv Series - Watch online', 'Wetv Series'),
            ('OG Series - Watch HD Video Online', 'OG Series'),
            ('Show_高清1080P在线观看平台', 'Show'),
            ('Show - 1080P在线观看平台', 'Show'),
            ('Plain Title', 'Plain Title'),
            ('', None),
            (None, None),
        ]
        for raw, expected in cases:
            got = _get_clean_title(raw)
            assert got == expected, (raw, got, expected)
        print('clean_title cases ok')

        assert _check_api_response({'code': '0.0', 'msg': 'x'}) is None
        assert _check_api_response({'code': '0.0'}) is None
        assert _check_api_response(
            {'code': '1.0',
             'msg': 'This content is not available in your area due to '
                    'copyright restrictions. Please choose other '
                    'videos.'}) == 'geo'
        assert _check_api_response(
            {'code': '1.0',
             'msg': '您所在区域暂无此内容版权（如设置VPN请关闭后重试）'}) == 'geo'
        assert _check_api_response(
            {'code': '2.0', 'msg': 'no such video'}) == \
            'Tencent said: no such video'
        print('check_api_response cases ok (geo en/zh, error, ok)')


    def _oracle_ckey_payload():
        # Payload construction only: the C++ draft encrypts with
        # placeholder AES key/IV (16 bytes each), so no real cKey is
        # reproduced here. Shape: |<ord-sum>|<payload>, whitespace
        # padded to a 16-byte multiple, uppercase hex (32 chars/block).
        placeholder_key = b'PLACEHOLDER_KEY!'
        placeholder_iv = b'PLACEHOLDER_IV!!'
        assert len(placeholder_key) == 16 and len(placeholder_iv) == 16

        video_id, timestamp, guid = 'ep1', 1700000000, 'a' * 16
        app_version, platform = '3.5.57', '10901'
        url = 'https://v.qq.com/x/cover/series1/ep1.html'
        ua = 'Mozilla/5.0 (Test) AppleWebKit/537.36 Chrome/120.0 ' \
             'Safari/537.36'
        payload = (f'{video_id}|{timestamp}|mg3c3b04ba|{app_version}|'
                   f'{guid}|{platform}|{url[:48]}|{ua.lower()[:48]}'
                   f'||Mozilla|Netscape|Windows x86_64|00|')
        plain = f'|{sum(map(ord, payload))}|{payload}'
        padded_len = -(-len(plain.encode()) // 16) * 16
        assert padded_len % 16 == 0 and padded_len >= len(plain.encode())
        print(f'ckey payload: {payload!r}')
        print(f'ckey plaintext prefix: |{sum(map(ord, payload))}|... '
              f'padded {len(plain.encode())} -> {padded_len} bytes, '
              f'hex {padded_len * 2} chars (placeholder key/iv)')


    def _oracle_playlists():
        # VQQSeries: data-vid paths, duplicate deduped (orderedSet).
        series_id = 'series1'
        webpage = (
            '<div data-vid="ep1" class="item '
            'episode-item-rect--number active">1</div>'
            '<div data-vid="ep2" class="item '
            'episode-item-rect--number">2</div>'
            '<div data-vid="ep1" class="item '
            'episode-item-rect--number">dup</div>')
        paths = [f'/x/cover/{series_id}/{vid}.html' for vid in re.findall(
            r'<div[^>]+data-vid="(?P<video_id>[^"]+)"[^>]+'
            r'class="[^"]+episode-item-rect--number', webpage)]
        entries = list(dict.fromkeys(
            urllib.parse.urljoin(
                'https://v.qq.com/x/cover/series1.html', p)
            for p in paths))
        assert entries == [
            'https://v.qq.com/x/cover/series1/ep1.html',
            'https://v.qq.com/x/cover/series1/ep2.html'], entries
        print(f'VQQSeries entries (ie_key=VQQVideo): {entries}')

        # WeTv/Iflix series: videoList paths.
        for base, sid, vids, ie_key in (
                ('https://wetv.vip/en/play/wseries1-Slug', 'wseries1',
                 ['wep1', 'wep2'], 'WeTvEpisode'),
                ('https://www.iflix.com/en/play/iseries1-Slug', 'iseries1',
                 ['iep1'], 'IflixEpisode')):
            entries = [urllib.parse.urljoin(base, f'/play/{sid}/{vid}')
                       for vid in vids]
            print(f'series entries (ie_key={ie_key}): {entries}')
        assert entries == ['https://www.iflix.com/play/iseries1/iep1']

        # WeTv series fallback anchors.
        webpage = ('<a class="play-video__link" '
                   'href="/play/wfallback/wep9">9</a>'
                   '<a class="play-video__link" '
                   'href="/play/wfallback/wep10">10</a>')
        paths = re.findall(
            r'<a[^>]+class="play-video__link"[^>]+href="(?P<path>[^"]+)',
            webpage)
        entries = [urllib.parse.urljoin(
            'https://wetv.vip/play/wfallback', p) for p in paths]
        assert entries == ['https://wetv.vip/play/wfallback/wep9',
                           'https://wetv.vip/play/wfallback/wep10']
        print(f'WeTvSeries fallback entries: {entries}')


    def main():
        _oracle_dispatch()
        _oracle_formats()
        _oracle_titles_and_errors()
        _oracle_ckey_payload()
        _oracle_playlists()
        print('oracle ok')
    main()

# ===== espn =====
def _part_espn():
    """Oracle for group40 espn.py portion of ytdlp.cpp.

    Plain-Python replication of key transformations in
    group40_draft_espn.cpp / upstream espn.py (ESPN, ESPNArticle,
    FiveThirtyEight, ESPNCricInfo, WatchESPN), using the same canned
    fixtures as group40_draft_espn_test.cpp. No upstream import, no
    network. Usage: python3 group40_draft_espn_oracle.py
    Prints the expected values the C++ tests assert, and self-checks
    the registration-order claim (ESPN/WatchESPN must precede
    ESPNArticle because suitable() is non-virtual in the port; upstream
    file order misdispatches WatchESPN) and the placeholder shapes
    (no real secret transcribed).
    """

    import base64
    import datetime
    import json
    import re
    import urllib.parse


    def espn_part():
        # ---- dispatch / registration order ----
        # Patterns as ported (ESPN (?x) flattened; others verbatim).
        espn_pat = (
            r'https?://(?:(?:(?:(?:\w+\.)+)?espn\.go|(?:www\.)?espn)\.com/'
            r'(?:(?:video/(?:clip|iframe/twitter)|)(?:.*?\?.*?\bid=|/_/id/)'
            r'|[^/]+/video/)|(?:www\.)espnfc\.(?:com|us)/(?:video/)?'
            r'[^/]+/\d+/video/)(?P<id>\d+)')
        proposed = [
            ('ESPN', espn_pat),
            ('WatchESPN',
             r'https?://(?:www\.)?espn\.com/(?:watch|espnplus)/player/_/id/'
             r'(?P<id>[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-'
             r'[0-9a-f]{12})'),
            ('ESPNArticle',
             r'https?://(?:espn\.go|(?:www\.)?espn)\.com/(?:[^/]+/)*'
             r'(?P<id>[^/]+)'),
            ('FiveThirtyEight',
             r'https?://(?:www\.)?fivethirtyeight\.com/features/'
             r'(?P<id>[^/?#]+)'),
            ('ESPNCricInfo',
             r'https?://(?:www\.)?espncricinfo\.com/(?:cricket-)?videos?/'
             r'[^#$&?/]+-(?P<id>\d+)'),
        ]
        # Upstream file order (ESPNArticle suitable() override saves it
        # upstream; the port's non-virtual suitable() cannot).
        upstream_order = [proposed[0], proposed[2], proposed[3],
                          proposed[4], proposed[1]]

        def dispatch(url, order=proposed):
            for key, pat in order:
                m = re.match(pat, url)
                if m:
                    return key, m.groupdict()
            return None, {}

        cases = [
            ('http://espn.go.com/video/clip?id=10365079',
             'ESPN', '10365079'),
            ('https://broadband.espn.go.com/video/clip?id=18910086',
             'ESPN', '18910086'),
            ('http://nonredline.sports.espn.go.com/video/clip?id=19744672',
             'ESPN', '19744672'),
            ('https://cdn.espn.go.com/video/clip/_/id/19771774',
             'ESPN', '19771774'),
            ('http://www.espn.com/video/clip?id=10365079',
             'ESPN', '10365079'),
            ('http://www.espn.com/video/clip/_/id/17989860',
             'ESPN', '17989860'),
            ('https://espn.go.com/video/iframe/twitter/?cms=espn'
             '&id=10365079', 'ESPN', '10365079'),
            ('http://www.espnfc.us/video/espn-fc-tv/86/video/3319154/x',
             'ESPN', '3319154'),
            ('http://www.espnfc.com/english-premier-league/23/video/'
             '3324163/x', 'ESPN', '3324163'),
            ('http://www.espn.com/espnw/video/26066627/x',
             'ESPN', '26066627'),
            # Empty-alternative branch of the flattened (?x) pattern.
            ('http://www.espn.com/watch/player?id=19141491',
             'ESPN', '19141491'),
            ('http://www.espn.com/watch/player?bucketId=257&id=19505875',
             'ESPN', '19505875'),
            ('https://www.espn.com/watch/player/_/id/'
             '11ce417a-6ac9-42b6-8a15-46aeb9ad5710',
             'WatchESPN', '11ce417a-6ac9-42b6-8a15-46aeb9ad5710'),
            ('https://www.espn.com/espnplus/player/_/id/'
             '90a2c85d-75e0-4b1e-a878-8e428a3cb2f3',
             'WatchESPN', '90a2c85d-75e0-4b1e-a878-8e428a3cb2f3'),
            ('http://espn.go.com/nba/recap?gameId=400793786',
             'ESPNArticle', 'recap?gameId=400793786'),
            ('http://espn.go.com/blog/golden-state-warriors/post/_/id/593/'
             'how-warriors-rapidly-regained-a-winning-edge',
             'ESPNArticle',
             'how-warriors-rapidly-regained-a-winning-edge'),
            ('http://fivethirtyeight.com/features/'
             'how-the-6-8-raiders-can-still-make-the-playoffs/',
             'FiveThirtyEight',
             'how-the-6-8-raiders-can-still-make-the-playoffs'),
            ('https://www.espncricinfo.com/video/'
             'finch-chasing-comes-with-risks-1289135',
             'ESPNCricInfo', '1289135'),
            ('https://www.espncricinfo.com/cricket-videos/'
             'mitchell-santner-1356225', 'ESPNCricInfo', '1356225'),
        ]
        for url, key, vid in cases:
            got_key, groups = dispatch(url)
            assert got_key == key, (url, got_key)
            assert groups['id'] == vid, (url, groups)
            print(f'dispatch {url} -> {key} id={vid}')

        # Order claim: upstream file order misdispatches WatchESPN to
        # ESPNArticle (its pattern swallows the uuid as id), and also
        # would swallow ESPN clip URLs if ESPN were not first. The
        # proposed order is therefore load-bearing, not cosmetic.
        watch_url = cases[12][0]
        got_key, groups = dispatch(watch_url, upstream_order)
        assert got_key == 'ESPNArticle', got_key
        assert groups['id'] == '11ce417a-6ac9-42b6-8a15-46aeb9ad5710'
        print('order check: upstream file order -> WatchESPN URL '
              'misdispatches to ESPNArticle; proposed order '
              '(ESPN, WatchESPN, ESPNArticle, FiveThirtyEight, '
              'ESPNCricInfo) is load-bearing')
        # Alphabetical ie_key order breaks it too.
        alpha = sorted(proposed, key=lambda kv: kv[0])
        assert dispatch(watch_url, alpha)[0] == 'ESPNArticle'
        print('order check: alphabetical ie_key order also breaks '
              'WatchESPN dispatch')
        # Uppercase uuid: WatchESPN pattern is lowercase-only upstream,
        # so the article pattern swallows it (pinned in C++ tests).
        got_key, _ = dispatch(
            'https://www.espn.com/watch/player/_/id/'
            '11CE417A-6AC9-42B6-8A15-46AEB9AD5710')
        assert got_key == 'ESPNArticle', got_key
        for url in ('https://example.com/video/clip?id=1',
                    'https://www.espn.com/'):
            assert dispatch(url)[0] is None, url
        print('dispatch negatives ok')

        # ---- ESPN clip: links traversal (same fixture as C++ test) ----
        clip = {
            'headline': 'Clip Title', 'caption': '',
            'description': 'Clip description',
            'thumbnail': 'https://img.example.com/thumb.jpg',
            'duration': '1302',
            'originalPublishDate': '2020-01-02T03:04:05Z',
            'links': {
                'source': {
                    'alert': 'https://cdn.example.com/alert.mp4',
                    'mezzanine': {
                        'hd': 'https://cdn.example.com/'
                              'mezz_720p30_2500k.mp4'},
                    'hd': {
                        '720': 'https://cdn.example.com/'
                               'hd_720p30_2500k.mp4',
                        'alert': 'https://cdn.example.com/alert2.mp4',
                        'dup': 'https://cdn.example.com/'
                               'mezz_720p30_2500k.mp4'},
                    'plain': 'https://cdn.example.com/'
                             'plain_360p30_800k.mp4',
                    'hls': {'main': 'https://cdn.example.com/master.m3u8'},
                    'f4m': {'clip': 'https://cdn.example.com/clip.f4m'},
                    'smil': {'clip': 'https://cdn.example.com/clip.smil'},
                    'num': 42,
                },
                'mobile': {
                    'low': 'https://cdn.example.com/'
                           'plain_360p30_800k.mp4',
                    'other': 'https://cdn.example.com/mobile.mp4',
                },
            },
        }
        format_urls = set()
        plain_formats = []
        manifest_fetches = []  # (ext, url, source_id) in traversal order

        def determine_ext(url):
            return url.rsplit('.', 1)[-1].split('?')[0]

        def extract_source(source_url, source_id=None):
            if source_url in format_urls:
                return
            format_urls.add(source_url)
            ext = determine_ext(source_url)
            if ext in ('smil', 'f4m', 'm3u8'):
                manifest_fetches.append((ext, source_url, source_id))
            else:
                f = {'url': source_url, 'format_id': source_id}
                mobj = re.search(r'(\d+)p(\d+)_(\d+)k\.', source_url)
                if mobj:
                    f.update({'height': int(mobj.group(1)),
                              'fps': int(mobj.group(2)),
                              'tbr': int(mobj.group(3))})
                if source_id == 'mezzanine':
                    f['quality'] = 1
                plain_formats.append(f)

        def traverse_source(source, base_source_id=None):
            for src_id, src_item in source.items():
                if src_id == 'alert':
                    continue
                elif isinstance(src_item, str):
                    extract_source(src_item, base_source_id)
                elif isinstance(src_item, dict):
                    traverse_source(
                        src_item,
                        f'{base_source_id}-{src_id}'
                        if base_source_id else src_id)

        traverse_source(clip['links']['source'])
        traverse_source(clip['links']['mobile'])
        # Upstream quirk: top-level string leaves get format_id=None;
        # 'mezzanine' quality only via the parent dict key.
        assert plain_formats == [
            {'url': 'https://cdn.example.com/mezz_720p30_2500k.mp4',
             'format_id': 'mezzanine', 'height': 720, 'fps': 30,
             'tbr': 2500, 'quality': 1},
            {'url': 'https://cdn.example.com/hd_720p30_2500k.mp4',
             'format_id': 'hd', 'height': 720, 'fps': 30, 'tbr': 2500},
            {'url': 'https://cdn.example.com/plain_360p30_800k.mp4',
             'format_id': None, 'height': 360, 'fps': 30, 'tbr': 800},
            {'url': 'https://cdn.example.com/mobile.mp4',
             'format_id': None},
        ], plain_formats
        assert manifest_fetches == [
            ('m3u8', 'https://cdn.example.com/master.m3u8', 'hls'),
            ('f4m', 'https://cdn.example.com/clip.f4m', 'f4m'),
            ('smil', 'https://cdn.example.com/clip.smil', 'smil'),
        ], manifest_fetches
        print(f'ESPN plain formats: {plain_formats}')
        print(f'ESPN manifest fetches (ext,url,source_id): '
              f'{manifest_fetches}')
        print('ESPN total formats in C++ test: 4 plain + m3u8 2 + '
              'f4m 2 + smil 1 = 9')
        # caption='' falsey -> description; int_or_none('1302');
        # unified_timestamp('2020-01-02T03:04:05Z').
        description = clip.get('caption') or clip.get('description')
        assert description == 'Clip description'
        assert int(clip['duration']) == 1302
        ts = int(datetime.datetime(
            2020, 1, 2, 3, 4, 5,
            tzinfo=datetime.timezone.utc).timestamp())
        assert ts == 1577934245, ts
        print(f'ESPN description={description!r} duration=1302 '
              f'timestamp={ts}')

        # ---- ESPNArticle / FiveThirtyEight regexes ----
        page = ('<html><div class="btn video-play-button big" '
                'data-id="4242"></div></html>')
        m = re.search(
            r'class=(["\']).*?video-play-button.*?\1[^>]+'
            r'data-id=["\'](?P<id>\d+)', page)
        assert m and m.group('id') == '4242'
        print('ESPNArticle -> http://espn.go.com/video/clip?id=4242 '
              'ie_key=ESPN')
        page = ('<html><iframe width="640" '
                'src="https://fivethirtyeight.abcnews.go.com/video/'
                'embed/123/456"></iframe></html>')
        m = re.search(
            r'<iframe[^>]+src=["\'](https?://fivethirtyeight\.abcnews'
            r'\.go\.com/video/embed/\d+/\d+)', page)
        assert m and m.group(1) == (
            'https://fivethirtyeight.abcnews.go.com/video/embed/123/456')
        print(f'FiveThirtyEight -> {m.group(1)} ie_key=AbcNewsVideo')

        # ---- ESPNCricInfo ----
        data = {
            'title': 'Cric Title', 'summary': 'Cric summary',
            'publishedAt': '', 'recordedAt': '2023-01-28T10:00:00Z',
            'duration': 87.5,
            'playbacks': [
                {'type': 'HLS',
                 'url': 'https://cdn.example.com/master.m3u8'},
                {'type': 'AUDIO',
                 'url': 'https://cdn.example.com/audio.mp3'},
                {'type': 'DASH',
                 'url': 'https://cdn.example.com/manifest.mpd'},
                {'type': 'HLS'},
            ],
        }

        def dict_get(d, keys):  # skip_false_values=True default
            for k in keys:
                v = d.get(k)
                if v:
                    return v
            return None

        date = dict_get(data, ('publishedAt', 'recordedAt'))
        assert date == '2023-01-28T10:00:00Z'
        upload_date = date[:10].replace('-', '')
        assert upload_date == '20230128'
        kinds = [(i.get('type'), bool(i.get('url')))
                 for i in data['playbacks']]
        assert kinds == [('HLS', True), ('AUDIO', True),
                         ('DASH', True), ('HLS', False)]
        print(f'ESPNCricInfo upload_date={upload_date} '
              f'duration={data["duration"]} playbacks={kinds} '
              f'-> HLS formats + AUDIO vcodec=none, DASH/url-less '
              f'ignored (C++ total 3 formats)')

        # ---- WatchESPN branch classification ----
        def branch(source_id):
            if 'DTC' in source_id:
                return 'DTC'
            if source_id == 'ESPN_FREE':
                return 'FREE'
            return 'MVPD'

        assert branch('ESPN_DTC_PLUS') == 'DTC'
        assert branch('ESPN_FREE') == 'FREE'
        assert branch('ESPN_TVE') == 'MVPD'
        print('WatchESPN branches: ESPN_DTC_PLUS->DTC, ESPN_FREE->FREE, '
              'ESPN_TVE->MVPD; missing sourceId -> ExtractorError '
              '(Python TypeError)')

        # Placeholders (never upstream literals).
        placeholders = {
            'api_key': 'PLACEHOLDER_ESPN_API_KEY',
            'software_statement': 'PLACEHOLDER_ADOBEPASS_SOFTWARE_STATEMENT',
            'asset_apikey': 'PLACEHOLDER_ESPN_ASSET_APIKEY',
            'refresh_token': 'PLACEHOLDER_ESPN_REFRESH_TOKEN',
            'mvpd_auth': 'PLACEHOLDER_ADOBEPASS_AUTH',
        }
        for name, value in placeholders.items():
            assert value.startswith('PLACEHOLDER_'), (name, value)
        print(f'placeholders: {placeholders}')

        # MVPD asset POST body: adobeToken=quote_plus(b64(auth)).
        body = ('adobeToken=' + urllib.parse.quote_plus(
            base64.b64encode(
                placeholders['mvpd_auth'].encode()).decode())
            + '&drmSupport=HLS')
        assert body == ('adobeToken='
                        'UExBQ0VIT0xERVJfQURPQkVQQVNTX0FVVEg%3D'
                        '&drmSupport=HLS'), body
        print(f'MVPD asset body: {body}')
        # _get_mvpd_resource shape (rating=None -> empty element).
        resource = (
            '<rss version="2.0" '
            'xmlns:media="http://search.yahoo.com/mrss/">'
            '<channel><title>espn1</title><item><title>MVPD Game</title>'
            '<guid>aaaaaaaa-2222-3333-4444-555555555555</guid>'
            '<media:rating scheme="urn:v-chip"></media:rating>'
            '</item></channel></rss>')
        print(f'MVPD resource: {resource}')

        # DTC bamgrid payloads: 'token' form-encoded in insertion
        # order, others JSON (C++ body is compact; Python json.dumps
        # spaces after separators -- noted deviation, same values).
        token_body = urllib.parse.urlencode({
            'subject_token': 'DEVASSERT',
            'subject_token_type':
                'urn:bamtech:params:oauth:token-type:device',
            'platform': 'android',
            'grant_type':
                'urn:ietf:params:oauth:grant-type:token-exchange',
        })
        assert token_body == (
            'subject_token=DEVASSERT&subject_token_type='
            'urn%3Abamtech%3Aparams%3Aoauth%3Atoken-type%3Adevice&'
            'platform=android&grant_type='
            'urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Atoken-exchange'
        ), token_body
        print(f'DTC token body: {token_body}')
        devices_body = json.dumps({
            'deviceFamily': 'android', 'applicationRuntime': 'android',
            'deviceProfile': 'tv', 'attributes': {}})
        print(f'DTC devices body (Python spacing): {devices_body}')
        print('DTC devices body (C++ compact): '
              '{"deviceFamily":"android","applicationRuntime":"android",'
              '"deviceProfile":"tv","attributes":{}}')
        # videoHref.format(scenario='browser~ssai')
        href = 'https://cdn.example.com/playback/{scenario}/manifest.json'
        assert href.format(scenario='browser~ssai') == (
            'https://cdn.example.com/playback/browser~ssai/manifest.json')
        print('DTC playback URL: https://cdn.example.com/playback/'
              'browser~ssai/manifest.json, http_headers='
              '{"authorization": "ACCTTOK"}')
        print('oracle espn_part: all assertions passed')
    espn_part()

if __name__ == '__main__':
    _part_radiofrance()
    _part_tencent()
    _part_espn()
    print('oracle_group40: all checks passed')
