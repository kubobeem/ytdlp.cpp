#!/usr/bin/env python3
"""Oracle for name-based batch 7: stageplus + thechosen
(TheChosenGroup only) + tumblr. Each part replicates upstream
logic on the same canned fixtures as the C++ tests and runs in
its own namespace (parts reuse helper names). No network."""

_STAGEPLUS = r'''
#!/usr/bin/env python3
"""Oracle for the batch7 stageplus draft (StagePlusVODConcertIE).

Replicates upstream yt_dlp/extractor/stageplus.py _real_extract
logic on the same canned fixtures as stageplus_draft_test.cpp,
with the draft's documented deviations (login/cookie/OAuth not
ported -> placeholder token; null keys dropped; data.node
missing -> error; missing performanceWorks -> empty entries;
1000-entry safety cap; upstream singular-'artist' album_artists
bug replicated). No network. Exit 0 iff all asserts pass.
"""
import calendar
import json
import re
from urllib.parse import urlparse

CHECKS = 0


def check(cond, msg):
    global CHECKS
    CHECKS += 1
    assert cond, msg


# ---- upstream utils, replicated for the fixture shapes ----

def url_or_none(url):
    if not isinstance(url, str):
        return None
    p = urlparse(url)
    return url if p.scheme in ("http", "https") and p.netloc else None


def float_or_none(v):
    try:
        return float(v)
    except (TypeError, ValueError):
        return None


def unified_timestamp(s):
    # Fixture dates are YYYY-MM-DD (upstream also accepts more).
    if not isinstance(s, str):
        return None
    m = re.fullmatch(r"(\d{4})-(\d{2})-(\d{2})", s)
    if not m:
        return None
    y, mo, d = (int(x) for x in m.groups())
    return calendar.timegm((y, mo, d, 0, 0, 0, 0, 0, 0))


def names(edges_owner):
    """traverse_obj(x, ('artists','edges',...,'node','name')) etc.:
    non-None names in order; empty result is discarded (None)."""
    out = []
    edges = (edges_owner or {}).get("edges") if isinstance(edges_owner, dict) else None
    for e in edges or []:
        n = ((e or {}).get("node") or {}).get("name") if isinstance(e, dict) else None
        if n is not None:
            out.append(n)
    return out or None


def drop_none(d):
    """traverse_obj dict transform + null-drop convention."""
    return {k: v for k, v in d.items() if v is not None and v != [] and v != {}}


# ---- upstream _real_extract, replicated ----

VALID_URL = r"https?://(?:www\.)?stage-plus\.com/video/(?P<id>vod_concert_\w+)"
PLACEHOLDER_TOKEN = "PLACEHOLDER_STAGEPLUS_ACCESS_TOKEN"
MAX_ENTRIES = 1000


def extract(node, concert_id, m3u8):
    """m3u8(url, video_id) -> (formats, subtitles), canned."""
    if not isinstance(node, dict):
        raise ValueError("no data.node object")  # draft: ExtractorError

    metadata = drop_none({
        "title": node.get("title"),
        "description": node.get("shortDescription")
        if isinstance(node.get("shortDescription"), str) else None,
        "artists": names(node.get("artists")),
        "timestamp": unified_timestamp(node.get("archiveReleaseDate")),
        "release_timestamp": unified_timestamp(node.get("productionDate")),
    })

    thumbnails = []
    for pic in node.get("pictures") or []:
        # lambda _, v: url_or_none(v['url']) -- KeyError filters out
        try:
            ok = url_or_none(pic["url"])
        except (KeyError, TypeError):
            ok = None
        if ok:
            thumbnails.append(drop_none(
                {"id": pic.get("name"), "url": pic.get("url")}))
    thumbnails = thumbnails or None

    works = []
    for v in node.get("performanceWorks") or []:
        # lambda _, v: v['id'] and url_or_none(v['stream']['url'])
        try:
            ok = v["id"] and url_or_none(v["stream"]["url"])
        except (KeyError, TypeError):
            ok = None
        if ok:
            works.append(v)

    entries = []
    for idx, video in enumerate(works[:MAX_ENTRIES], 1):
        formats, subtitles = m3u8(video["stream"]["url"], video["id"])
        work = video.get("work") or {}
        chapters = []
        for cp in video.get("cuePoints") or []:
            try:
                mark_ok = float_or_none(cp["mark"]) is not None
            except (KeyError, TypeError):
                mark_ok = False
            if mark_ok:
                chapters.append(drop_none({
                    "title": cp.get("title"),
                    "start_time": float_or_none(cp.get("mark")),
                }))
        composers = [c["name"] for c in work.get("composers") or []
                     if isinstance(c, dict) and c.get("name") is not None] or None
        entry = {
            "id": video["id"],
            "formats": formats,
            "subtitles": subtitles,
            "album": metadata.get("title"),
            # upstream bug: metadata.get('artist') -- always None
            "album_artists": metadata.get("artist"),
            "track_number": idx,
        }
        entry.update(metadata)
        entry.update(drop_none({
            "title": work.get("title"),
            "track": work.get("title"),
            "duration": float_or_none(video.get("duration")),
            "chapters": chapters or None,
            "artists": names(video.get("artists")),
            "composers": composers,
            "genre": (work.get("genre") or {}).get("title"),
        }))
        entries.append(drop_none(entry))

    result = {}
    if thumbnails is not None:
        result["thumbnails"] = thumbnails
    result.update(metadata)
    result["id"] = concert_id
    result["_type"] = "playlist"
    result["entries"] = entries
    return result


# ---- fixtures (mirror stageplus_draft_test.cpp) ----

MAIN_NODE = {
    "title": "Concert Title", "shortDescription": "Desc",
    "artists": {"edges": [{"node": {"name": "Yuja Wang"}},
                          {"node": {"name": "Lorenzo Viotti"}},
                          {"node": {}}, {"node": {"name": None}}]},
    "archiveReleaseDate": "2023-03-31", "productionDate": "2021-07-09",
    "pictures": [{"url": "https://img.example.com/1.jpg", "name": "cover",
                  "type": "landscape"},
                 {"url": "not a url", "name": "bad"},
                 {"url": "https://img.example.com/2.jpg"},
                 {"name": "nourl"}],
    "performanceWorks": [
        {"id": "performance_work_pw1", "duration": 2207,
         "stream": {"url": "https://cdn.example.com/pw1.m3u8"},
         "cuePoints": [{"mark": 0, "title": "Intro"},
                       {"mark": "bad", "title": "Bad"},
                       {"mark": "12.5", "title": "Mid"},
                       {"mark": 60}],
         "artists": {"edges": [{"node": {"name": "Yuja Wang"}},
                               {"node": {}}]},
         "work": {"title": "Piano Concerto No. 2",
                  "composers": [{"name": "Sergei Rachmaninoff"}, {}],
                  "genre": {"title": "Instrumental Concerto"}}},
        {"id": "", "stream": {"url": "https://cdn.example.com/skip1.m3u8"}},
        {"id": "performance_work_badurl", "stream": {"url": "bad"}},
        {"id": "performance_work_nostream"},
        {"id": "performance_work_pw2",
         "stream": {"url": "https://cdn.example.com/pw2.m3u8"}},
    ],
}

fetched = []


def canned_m3u8(url, video_id):
    fetched.append((url, video_id))
    assert "skip1" not in url, "filtered work fetched"
    formats = [{"format_id": "hls-720", "ext": "mp4",
                "protocol": "m3u8_native"},
               {"format_id": "hls-360", "ext": "mp4",
                "protocol": "m3u8_native"}]
    subtitles = {"en": [{"url": "https://cdn.example.com/subs-en.m3u8"}]}
    return formats, subtitles


def main():
    # ---- _VALID_URL / match_id ----
    for url, want in [
        ("https://www.stage-plus.com/video/vod_concert_ABC123", "vod_concert_ABC123"),
        ("https://stage-plus.com/video/vod_concert_ABC123", "vod_concert_ABC123"),
        ("http://www.stage-plus.com/video/vod_concert_ABC123", "vod_concert_ABC123"),
        ("https://www.stage-plus.com/video/vod_concert_ABC123/extra", "vod_concert_ABC123"),
        ("https://www.stage-plus.com/video/vod_concert_ABC123-x", "vod_concert_ABC123"),
        ("https://www.stage-plus.com/video/abc123", None),
        ("https://www.stage-plus.com/live/vod_concert_ABC123", None),
        ("https://evil-stage-plus.com/video/vod_concert_ABC123", None),
        ("https://www.stage-plus.com.evil.com/video/vod_concert_ABC123", None),
        ("https://www.example.com/video/vod_concert_ABC123", None),
    ]:
        m = re.match(VALID_URL, url)
        check((m.group("id") if m else None) == want, f"valid_url {url}")

    # ---- GraphQL request body shape ----
    body = json.dumps({"query": "query videoDetailPage($videoId: ID!)",
                       "variables": {"videoId": "vod_concert_MAIN"},
                       "operationName": "videoDetailPage"},
                      separators=(",", ":"))
    check('"operationName":"videoDetailPage"' in body, "operationName")
    check('"videoId":"vod_concert_MAIN"' in body, "videoId")
    check(f"Bearer {PLACEHOLDER_TOKEN}" ==
          "Bearer PLACEHOLDER_STAGEPLUS_ACCESS_TOKEN", "auth header")

    # ---- main concert ----
    r = extract(MAIN_NODE, "vod_concert_MAIN", canned_m3u8)
    check(r["_type"] == "playlist", "_type")
    check(r["id"] == "vod_concert_MAIN", "id")
    check(r["title"] == "Concert Title", "title")
    check(r["description"] == "Desc", "description")
    check(r["artists"] == ["Yuja Wang", "Lorenzo Viotti"], "artists")
    check(r["timestamp"] == 1680220800, "timestamp")
    check(r["release_timestamp"] == 1625788800, "release_timestamp")
    check(r["thumbnails"] == [
        {"id": "cover", "url": "https://img.example.com/1.jpg"},
        {"url": "https://img.example.com/2.jpg"}], "thumbnails")
    check(len(r["entries"]) == 2, "entries count")
    check(fetched == [("https://cdn.example.com/pw1.m3u8",
                       "performance_work_pw1"),
                      ("https://cdn.example.com/pw2.m3u8",
                       "performance_work_pw2")], "m3u8 fetches")

    e0 = r["entries"][0]
    check(e0["id"] == "performance_work_pw1", "e0 id")
    check(e0["title"] == e0["track"] == "Piano Concerto No. 2", "e0 title/track")
    check(e0["track_number"] == 1, "e0 track_number")
    check(e0["duration"] == 2207.0, "e0 duration")
    check(e0["album"] == "Concert Title", "e0 album")
    check("album_artists" not in e0, "e0 album_artists bug replicated")
    check(e0["description"] == "Desc", "e0 description inherited")
    check(e0["timestamp"] == 1680220800, "e0 timestamp inherited")
    check(e0["release_timestamp"] == 1625788800, "e0 release inherited")
    check(e0["artists"] == ["Yuja Wang"], "e0 artists override")
    check(e0["composers"] == ["Sergei Rachmaninoff"], "e0 composers")
    check(e0["genre"] == "Instrumental Concerto", "e0 genre")
    check(e0["chapters"] == [{"title": "Intro", "start_time": 0.0},
                             {"title": "Mid", "start_time": 12.5},
                             {"start_time": 60.0}], "e0 chapters")
    check(len(e0["formats"]) == 2, "e0 formats")
    check(all(f["ext"] == "mp4" and "hls" in f["format_id"]
               for f in e0["formats"]), "e0 format ext/id")
    check("en" in e0["subtitles"], "e0 subtitles")

    e1 = r["entries"][1]
    check(e1["id"] == "performance_work_pw2", "e1 id")
    check(e1["track_number"] == 2, "e1 track_number")
    check(e1["title"] == "Concert Title", "e1 title inherited")
    check(e1["artists"] == ["Yuja Wang", "Lorenzo Viotti"],
          "e1 artists inherited")
    check(e1["album"] == "Concert Title", "e1 album")
    for k in ("album_artists", "track", "duration", "chapters",
              "composers", "genre"):
        check(k not in e1, f"e1 no {k}")
    check(len(e1["formats"]) == 2 and "subtitles" in e1, "e1 formats/subs")

    # ---- empty / missing works, mistyped metadata ----
    r = extract({"title": "Empty Concert", "performanceWorks": [],
                 "pictures": []}, "vod_concert_EMPTY", canned_m3u8)
    check(r["entries"] == [] and r["title"] == "Empty Concert", "empty")
    for k in ("thumbnails", "description", "artists", "timestamp",
              "release_timestamp"):
        check(k not in r, f"empty no {k}")

    r = extract({"title": "No Works", "shortDescription": 123,
                 "archiveReleaseDate": "not a date",
                 "productionDate": 12345,
                 "artists": {"edges": []}},
                "vod_concert_NOWORKS", canned_m3u8)
    check(r["entries"] == [] and r["title"] == "No Works", "noworks")
    for k in ("description", "timestamp", "release_timestamp",
              "artists", "thumbnails"):
        check(k not in r, f"noworks no {k}")

    # ---- safety cap ----
    many = {"title": "Many", "performanceWorks": [
        {"id": f"performance_work_m{i}",
         "stream": {"url": "https://cdn.example.com/m.m3u8"}}
        for i in range(1005)]}
    r = extract(many, "vod_concert_MANY", canned_m3u8)
    check(len(r["entries"]) == 1000, "cap entries")
    check(r["entries"][-1]["track_number"] == 1000, "cap track_number")

    # ---- missing node raises ----
    for bad in (None, "x", 42):
        try:
            extract(bad, "vod_concert_NONODE", canned_m3u8)
            check(False, f"node {bad!r} should raise")
        except ValueError:
            check(True, f"node {bad!r} raises")

    print(f"stageplus_oracle: {CHECKS} checks passed")


if __name__ == "__main__":
    main()
'''

_THECHOSEN = r'''
#!/usr/bin/env python3
"""Oracle for batch7 thechosen draft (TheChosenGroupIE only).

Pure-Python reimplementation of the upstream logic
(thechosen.py TheChosenGroupIE + frontro.py
FrontroGroupBaseIE/FrontoBaseIE) over the same canned
fixtures as thechosen_draft_test.cpp. No network. Asserts
exit non-zero on mismatch; prints OK and exits 0 otherwise.

Deviations modelled (same as the C++ draft):
- cookie frAccessToken auth not ported -> no authorization
  header (upstream anonymous case).
- single eager page, 500-entry cap (upstream first=500).
- missing data/pageContainer keys are fatal; a null
  pageContainer yields an empty playlist.
- null-valued keys dropped; {str} is a type filter.
"""
import datetime
import json
import re

VALID_URL = r"https?://(?:www\.)?watch\.thechosen\.tv/group/(?P<id>[0-9]+)"
CHANNEL_ID = "12884901895"
VIDEO_URL_TMPL = "https://watch.thechosen.tv/watch/%s"
VIDEO_IE_KEY = "TheChosen"  # already registered in group13
CAP = 500
QUERY = """query PaginatedStaticPageContainer($channelID: ID!, $pageContainerID: ID!) {
                              pageContainer(ChannelID: $channelID, PageContainerID: $pageContainerID) {
                                ... on StaticPageContainer { id title updatedAt createdAt itemRefs {edges {node {
                                        id contentItem { ... on ItemVideo { videoItem: item {
                                            id
                                        }}}
                                    }}}
                                }
                              }
                            }"""


def parse_iso8601(s):
    if not isinstance(s, str):
        return None
    try:
        dt = datetime.datetime.fromisoformat(s.replace("Z", "+00:00"))
    except ValueError:
        return None
    if dt.tzinfo is None:
        dt = dt.replace(tzinfo=datetime.timezone.utc)
    return int(dt.timestamp())


def build_request(group_id):
    body = {
        "operationName": "PaginatedStaticPageContainer",
        "variables": {
            "channelID": CHANNEL_ID,
            "first": 500,
            "pageContainerID": group_id,
        },
        "query": QUERY,
    }
    headers = {"content-type": "application/json"}  # no auth: cookie not ported
    return "https://api.frontrow.cc/query", body, headers


def extract(group_id, resp):
    # Python: ['data']['pageContainer'] raises KeyError if absent.
    metadata = resp["data"]["pageContainer"]
    entries = []
    edges = []
    if isinstance(metadata, dict):
        item_refs = metadata.get("itemRefs")
        if isinstance(item_refs, dict) and isinstance(item_refs.get("edges"), list):
            edges = item_refs["edges"]
    for edge in edges:
        if len(entries) >= CAP:
            break
        try:
            video_id = edge["node"]["contentItem"]["videoItem"]["id"]
        except (KeyError, TypeError):
            continue
        if not isinstance(video_id, str):  # {str} type filter
            continue
        entries.append({
            "_type": "url",
            "ie_key": VIDEO_IE_KEY,
            "id": video_id,
            "url": VIDEO_URL_TMPL % video_id,
        })
    info = {"_type": "playlist", "id": group_id, "entries": entries}
    if isinstance(metadata, dict):
        if isinstance(metadata.get("title"), str):
            info["title"] = metadata["title"]
        ts = parse_iso8601(metadata.get("createdAt"))
        if ts is not None:
            info["timestamp"] = ts
        mts = parse_iso8601(metadata.get("updatedAt"))
        if mts is not None:
            info["modified_timestamp"] = mts
    return info


def main():
    # suitable / match_id (re.match semantics), disjoint from
    # TheChosenIE's (video|watch) pattern.
    m = re.match(VALID_URL, "https://watch.thechosen.tv/group/309237658592")
    assert m and m.group("id") == "309237658592"
    assert re.match(VALID_URL, "http://www.watch.thechosen.tv/group/42")
    assert re.match(VALID_URL, "https://watch.thechosen.tv/group/123abc").group("id") == "123"
    for bad in (
        "https://watch.thechosen.tv/video/184683594325",
        "https://watch.thechosen.tv/watch/184683594325",
        "https://watch.thechosen.tv/group/abc",
        "https://watch.thechosen.tv/group/",
        "https://example.com/group/123",
    ):
        assert not re.match(VALID_URL, bad), bad

    # Request shape.
    url, body, headers = build_request("309237658592")
    assert url == "https://api.frontrow.cc/query"
    assert body["operationName"] == "PaginatedStaticPageContainer"
    assert body["variables"] == {
        "channelID": "12884901895", "first": 500,
        "pageContainerID": "309237658592"}
    assert "StaticPageContainer" in body["query"]
    assert "ItemVideo" in body["query"]
    assert "$first" not in body["query"]  # upstream quirk kept
    assert headers == {"content-type": "application/json"}
    json.dumps(body)  # serialisable, as upstream json.dumps

    # Main fixture: upstream _TESTS (Season 3, 8 entries,
    # timestamp 1746203969).
    resp = {"data": {"pageContainer": {
        "id": "309237658592", "title": "Season 3",
        "createdAt": "2025-05-02T16:39:29.000Z",
        "updatedAt": "2025-05-03T00:00:00Z",
        "itemRefs": {"edges": [
            {"node": {"id": f"n{i}", "contentItem": {"videoItem": {
                "id": f"18468359432{i}"}}}} for i in range(8)]}}}}
    info = extract("309237658592", resp)
    assert info["_type"] == "playlist" and info["id"] == "309237658592"
    assert info["title"] == "Season 3"
    assert info["timestamp"] == 1746203969
    assert info["modified_timestamp"] > 1746203969
    assert len(info["entries"]) == 8
    assert info["entries"][0] == {
        "_type": "url", "ie_key": "TheChosen", "id": "184683594320",
        "url": "https://watch.thechosen.tv/watch/184683594320"}
    assert info["entries"][7]["id"] == "184683594327"

    # Filtering: int id / missing branches dropped, "" kept;
    # bad dates dropped.
    resp = {"data": {"pageContainer": {
        "title": "Mixed", "createdAt": "bad-date", "updatedAt": 123,
        "itemRefs": {"edges": [
            {"node": {"contentItem": {"videoItem": {"id": "aaa"}}}},
            {"node": {"contentItem": {"videoItem": {"id": 123}}}},
            {"node": {}},
            {"node": None},
            {"node": {"contentItem": {}}},
            {"node": {"contentItem": {"videoItem": {"id": ""}}}},
            {"node": {"contentItem": {"videoItem": {"id": "bbb"}}}},
        ]}}}}
    info = extract("111", resp)
    assert [e["id"] for e in info["entries"]] == ["aaa", "", "bbb"]
    assert info["entries"][1]["url"] == "https://watch.thechosen.tv/watch/"
    assert "timestamp" not in info and "modified_timestamp" not in info

    # Null pageContainer -> empty playlist, no metadata.
    info = extract("222", {"data": {"pageContainer": None}})
    assert info == {"_type": "playlist", "id": "222", "entries": []}

    # Missing keys are fatal.
    for bad_resp in ({"data": {}}, {"errors": [{"message": "nope"}]}):
        try:
            extract("333", bad_resp)
        except KeyError:
            pass
        else:
            raise AssertionError(f"expected KeyError for {bad_resp!r}")

    # Non-string title dropped; tz-aware date; non-list edges.
    resp = {"data": {"pageContainer": {
        "title": 5, "createdAt": "2025-01-01T00:00:00+09:00",
        "itemRefs": {"edges": "not-a-list"}}}}
    info = extract("555", resp)
    assert "title" not in info
    assert info["timestamp"] == 1735657200
    assert info["entries"] == []

    # Eager cap: 600 edges -> 500 entries, order preserved.
    resp = {"data": {"pageContainer": {"title": "Big", "itemRefs": {
        "edges": [{"node": {"contentItem": {"videoItem": {
            "id": f"v{i}"}}}} for i in range(600)]}}}}
    info = extract("999", resp)
    assert len(info["entries"]) == 500
    assert info["entries"][499]["id"] == "v499"

    print("thechosen_oracle: OK")


if __name__ == "__main__":
    main()
'''

_TUMBLR = r'''
"""Oracle for batch7 part: tumblr.py (TumblrIE only).

Plain-Python replication of the transformations in
tumblr_draft.cpp / upstream tumblr.py, using the same canned
fixtures as tumblr_draft_test.cpp. No upstream import, no
network. Usage: python3 tumblr_oracle.py
Prints the expected values the C++ tests assert.

Registration order: single class (Tumblr); nothing load-bearing
inside this part, but it must precede Generic/UnsupportedURL
in the whole registry (first match wins). Do not sort by
ie_key.
"""

import json
import re


def _drop_none(d):
    return {k: v for k, v in d.items() if v is not None}


def _int_or_none(v):
    try:
        return int(v)
    except (TypeError, ValueError):
        return None


# ---- dispatch / _VALID_URL ----
_VALID_URL = (
    r'https?://(?P<blog_name_1>[^/?#&]+)\.tumblr\.com/'
    r'(?:post|video|(?P<blog_name_2>[a-zA-Z\d-]+))/'
    r'(?P<id>[0-9]+)(?:$|[/?#])')


def _match(url):
    m = re.match(_VALID_URL, url)
    if not m:
        return None
    blog_1, blog_2, video_id = m.groups()
    return blog_2 or blog_1, video_id


cases = [
    ('http://tatianamaslanydaily.tumblr.com/post/54196191430/x',
     ('tatianamaslanydaily', '54196191430')),
    ('https://blog.tumblr.com/video/12345', ('blog', '12345')),
    ('https://www.tumblr.com/autumnsister/765162750456578048'
     '?source=share', ('autumnsister', '765162750456578048')),
    ('https://my-blog.tumblr.com/post/123#frag', ('my-blog', '123')),
    # <blog>.tumblr.com/<other>/<id> extracts from <other>.
    ('https://lambda.tumblr.com/otherblog/1212',
     ('otherblog', '1212')),
    ('https://tumblr.com/post/123', None),
    ('https://blog.tumblr.com/post/abc', None),
    ('https://blog.tumblr.com/123', None),
    ('https://example.com/post/123', None),
]
for url, want in cases:
    got = _match(url)
    assert got == want, (url, got, want)
print('dispatch:', len(cases), 'cases ok')

# ---- pre-login token / api_only / iframe regexes ----
assert re.search(r'"API_TOKEN":\s*"(\w+)"',
                 '{"API_TOKEN": "TOK123abc"}').group(1) == 'TOK123abc'
assert re.search(r'"API_TOKEN":\s*"(\w+)"', 'no token') is None
_api_only = r'(tumblr.com|^)/(safe-mode|login_required|blog/view)'
assert re.search(_api_only,
                 'https://www.tumblr.com/login_required/delta')
assert re.search(_api_only,
                 'https://www.tumblr.com/blog/view/epsilon/555')
assert re.search(_api_only, 'https://www.tumblr.com/safe-mode')
assert not re.search(_api_only, 'http://alpha.tumblr.com/post/111')

_iframe = r"src='(https?://www\.tumblr\.com/video/alpha/111/[^']+)'"
page = ("<iframe src='https://www.tumblr.com/video/alpha/111/abc'>"
        '</iframe>')
assert re.search(_iframe, page).group(1).endswith('/abc')
# Double-quoted src and wrong blog do not match.
assert not re.search(
    _iframe,
    '<iframe src="https://www.tumblr.com/video/alpha/111/abc">')
assert not re.search(
    _iframe,
    "<iframe src='https://www.tumblr.com/video/other/111/abc'>")
print('token/api_only/iframe regexes ok')

# ---- traverse_obj branch semantics (hand-replicated) ----


def _content(post):
    """((('trail', 0), None), 'content', ..., {dict}): trail[0]
    content dicts followed by root content dicts, None/{} out.
    Ellipsis over a dict branches over its values."""
    out = []
    trail = post.get('trail')
    sources = []
    if isinstance(trail, list) and trail:
        sources.append(trail[0])
    sources.append(post)
    for src in sources:
        if not isinstance(src, dict):
            continue
        content = src.get('content')
        if isinstance(content, list):
            items = content
        elif isinstance(content, dict):
            items = list(content.values())
        else:
            items = []
        out.extend(i for i in items if isinstance(i, dict) and i)
    return out


def _timestamp(post):
    """((('trail', 0, 'post'), None), 'timestamp',
    {int_or_none}, any): first non-None, 0 kept."""
    trail = post.get('trail')
    if isinstance(trail, list) and trail and isinstance(trail[0], dict):
        inner = trail[0].get('post')
        if isinstance(inner, dict):
            ts = _int_or_none(inner.get('timestamp'))
            if ts is not None:
                return ts
    return _int_or_none(post.get('timestamp'))


def _tags(post):
    """('tags', ..., {str}): always a list, '' kept."""
    tags = post.get('tags')
    if isinstance(tags, list):
        items = tags
    elif isinstance(tags, dict):
        items = list(tags.values())
    else:
        items = []
    return [t for t in items if isinstance(t, str)]


def _description(post, og_desc):
    content = _content(post)
    if content:
        # Deviation: non-string/missing text skipped (upstream
        # join would TypeError).
        joined = '\n\n'.join(
            i['text'] for i in content
            if i.get('type') == 'text' and isinstance(i.get('text'), str))
        return joined or None
    return og_desc


mu = {
    'summary': '', 'blog_name': 'mu', 'like_count': '55',
    'reblog_count': 'bad', 'tags': ['keep', 3, None, '', 'also'],
    'is_nsfw': 1, 'timestamp': 1700001111,
    'trail': [{'post': {'timestamp': 'bad'},
               'content': [{'type': 'text', 'text': 'Trail text'}]}],
    'content': [{'type': 'text', 'text': 'Root text'},
                {'type': 'video', 'provider': 'tumblr',
                 'media': {'url': 'https://cdn.example.com/mu.mp4'}}],
}
assert _description(mu, 'og') == 'Trail text\n\nRoot text'
assert _timestamp(mu) == 1700001111
assert _tags(mu) == ['keep', '', 'also']
assert _int_or_none(mu['like_count']) == 55
assert _int_or_none(mu['reblog_count']) is None
assert {True: 18, False: 0}.get(mu['is_nsfw']) == 18
assert {True: 18, False: 0}.get(False) == 0
assert {True: 18, False: 0}.get('yes') is None
assert _tags({}) == []
assert _tags({'tags': {'a': 't1', 'b': 2, 'c': 't2'}}) == ['t1', 't2']
psi_content = _content({'content': {
    'x': {'type': 'text', 'text': 'Dict text'},
    'y': {'type': 'video'}, 'z': {}}})
assert [c['type'] for c in psi_content] == ['text', 'video']
# Content exists but no text -> no description, og not used.
assert _description(
    {'content': [{'type': 'video', 'media': {}}]}, 'og') is None
assert _description({}, 'og desc') == 'og desc'
assert _description(
    {'content': [{'type': 'text', 'text': ''},
                 {'type': 'video'}]}, 'og') is None
print('traverse/description/timestamp/tags/age ok')

# ---- providers / entries / merge ----
_PROVIDERS = {
    'instagram': 'Instagram', 'vimeo': 'Vimeo',
    'youtube': 'Youtube', 'dailymotion': 'Dailymotion',
    'tiktok': 'TikTok', 'twitch_live': 'TwitchStream',
    'bandcamp': None, 'soundcloud': None,
}
_UNSUPPORTED = {'spotify'}


def _url_result(url, ie_key):
    out = {'_type': 'url', 'url': url}
    if ie_key is not None:
        out['ie_key'] = ie_key
    return out


def _entries(post, og_video_url=None, api_only=False):
    """Returns (entries, fallback_format, ignored, unknown,
    last_video_json)."""
    entries, ignored, unknown = [], set(), set()
    fallback = None
    last = None
    for video in _content(post):
        if video.get('type') not in ('video', 'audio'):
            continue
        last = video
        media = video.get('media') or {}
        if api_only and not media.get('url') and not video.get('url'):
            raise ValueError('dashboard-only')
        provider = video.get('provider')
        if provider in ('tumblr', None):
            fallback = _drop_none({
                'url': media.get('url') or og_video_url,
                'width': _int_or_none(media.get('width')),
                'height': _int_or_none(media.get('height')),
            })
            continue
        if provider in _UNSUPPORTED:
            ignored.add(provider)
            continue
        if provider and provider not in _PROVIDERS:
            unknown.add(provider)
        if video.get('url'):
            entries.append(
                _url_result(video['url'], _PROVIDERS.get(provider)))
    return entries, fallback, ignored, unknown, last


eta = {'content': [
    {'type': 'video', 'provider': 'youtube',
     'url': 'https://www.youtube.com/watch?v=yt1'},
    {'type': 'audio', 'provider': 'bandcamp',
     'url': 'https://artist.bandcamp.com/album/x'},
    {'type': 'audio', 'provider': 'soundcloud',
     'url': 'https://soundcloud.com/a/b'},
    {'type': 'video', 'provider': 'instagram',
     'url': 'https://www.instagram.com/p/xyz/'},
    {'type': 'video', 'provider': 'vimeo',
     'url': 'https://vimeo.com/12345'},
    {'type': 'video', 'provider': 'dailymotion',
     'url': 'https://www.dailymotion.com/video/x1'},
    {'type': 'video', 'provider': 'tiktok',
     'url': 'https://www.tiktok.com/@a/video/1'},
    {'type': 'video', 'provider': 'twitch_live',
     'url': 'https://www.twitch.tv/someone'},
    {'type': 'video', 'provider': 'myspace',
     'url': 'https://example.com/myspace.mp4'},
    {'type': 'audio', 'provider': 'spotify',
     'url': 'https://open.spotify.com/track/1'},
    {'type': 'video', 'provider': 'tumblr',
     'media': {'url': 'https://cdn.example.com/eta.mp4'}},
]}
entries, fallback, ignored, unknown, _ = _entries(eta)
assert [e.get('ie_key') for e in entries] == [
    'Youtube', None, None, 'Instagram', 'Vimeo', 'Dailymotion',
    'TikTok', 'TwitchStream', None]
assert fallback == {'url': 'https://cdn.example.com/eta.mp4'}
assert ignored == {'spotify'} and unknown == {'myspace'}
# Tumblr entry is inserted at 0: 9 external + 1 tumblr = 10.
assert len(entries) + 1 == 10

# Spotify only -> ignored, no entries (expected error upstream).
entries, fallback, ignored, unknown, _ = _entries({'content': [
    {'type': 'audio', 'provider': 'spotify',
     'url': 'https://open.spotify.com/track/2'}]})
assert entries == [] and fallback is None and ignored == {'spotify'}

# Unknown provider without url -> warning only, no entry.
entries, fallback, ignored, unknown, _ = _entries({'content': [
    {'type': 'text', 'text': 'words'},
    {'type': 'video', 'provider': 'myspace'}]})
assert entries == [] and unknown == {'myspace'}

# Dashboard-only with no url anywhere raises in the loop.
try:
    _entries({'content': [{'type': 'video', 'provider': 'tumblr',
                           'media': {}}]}, api_only=True)
    raise AssertionError('expected dashboard-only error')
except ValueError:
    pass

# Last fallback wins; poster from last video/audio overall.
omicron = {'content': [
    {'type': 'video', 'provider': 'tumblr',
     'media': {'url': 'https://cdn.example.com/first.mp4'},
     'poster': [{'url': 'https://img.example.com/first.jpg'}]},
    {'type': 'audio', 'provider': 'tumblr',
     'media': {'url': 'https://cdn.example.com/second.mp3'},
     'poster': [{'url': 'not a url'}]},
    {'type': 'audio', 'provider': 'youtube',
     'url': 'https://www.youtube.com/watch?v=after',
     'poster': [{'url': 'https://img.example.com/last.jpg'}]},
]}
entries, fallback, _, _, last = _entries(omicron)
assert fallback['url'] == 'https://cdn.example.com/second.mp3'
assert last['poster'][0]['url'] == 'https://img.example.com/last.jpg'
assert len(entries) == 1 and entries[0]['ie_key'] == 'Youtube'
print('providers/entries/fallback/poster-leak ok')

# ---- iframe formats ----
_opts = r'data-crt-options=(["\'])(?P<options>.+?)\1'
iframe = ('<div data-crt-options=\'{"duration":127,'
          '"hdUrl":"https://cdn.example.com/alpha_720.mp4"}\'></div>'
          '<video><source '
          'src="https://cdn.example.com/alpha_360.mp4"></video>')
options = json.loads(
    re.search(_opts, iframe).group('options'))
assert options == {'duration': 127,
                   'hdUrl': 'https://cdn.example.com/alpha_720.mp4'}
_sd = r'<source[^>]+src=(["\'])(?P<url>.+?)\1'
sd_url = re.search(_sd, iframe).group('url')
sources = [(sd_url, 'sd'), (options['hdUrl'], 'hd')]
formats = [_drop_none({
    'url': u, 'format_id': fid,
    'height': _int_or_none(
        (re.search(r'_(\d+)\.\w+$', u) or [None, None])[1]
        if re.search(r'_(\d+)\.\w+$', u) else None),
    'quality': q,
}) for q, (u, fid) in enumerate(sources)]
assert formats == [
    {'url': 'https://cdn.example.com/alpha_360.mp4',
     'format_id': 'sd', 'height': 360, 'quality': 0},
    {'url': 'https://cdn.example.com/alpha_720.mp4',
     'format_id': 'hd', 'height': 720, 'quality': 1},
]
# Query string defeats the anchored height regex.
assert re.search(r'_(\d+)\.\w+$',
                 'https://cdn.example.com/pi_720.mp4?token=x') is None
# Malformed options JSON -> parse failure -> ignored upstream.
try:
    json.loads(re.search(_opts,
                         "<div data-crt-options='{not json}'>")
               .group('options'))
    raise AssertionError('expected JSON error')
except ValueError:
    pass
print('iframe formats ok')

# ---- title / info merge shapes ----
_title = r'(?s)<title>(?P<title>.*?)(?: \| Tumblr)?</title>'
assert re.search(_title, '<title>Fish &amp; Chips | Tumblr</title>'
                 ).group('title') == 'Fish &amp; Chips'
assert re.search(_title, '<title>Gamma Title</title>'
                 ).group('title') == 'Gamma Title'

info = {'id': '555', 'title': 'epsilon',
        'description': 'Dash text', 'tags': []}
single = {**info, **_url_result(
    'https://www.youtube.com/watch?v=abc123', 'Youtube')}
assert single['id'] == '555' and single['_type'] == 'url'
assert single['ie_key'] == 'Youtube'
playlist = {**info, '_type': 'playlist', 'entries': []}
assert playlist['entries'] == []  # ignore_no_formats fallthrough
print('title/merge ok')

print('tumblr oracle: all ok')
'''


def _run(name, src):
    exec(compile(src, name, "exec"), {"__name__": "__main__"})


if __name__ == "__main__":
    _run("stageplus_oracle.py", _STAGEPLUS)
    _run("thechosen_oracle.py", _THECHOSEN)
    _run("tumblr_oracle.py", _TUMBLR)
    print("oracle_stageplus_thechosen_tumblr: all ok")
