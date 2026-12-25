#!/usr/bin/env python3
"""Oracle checks for group51 patterns."""
import re
cases = [
    (r"https?://app\.cybrary\.it/browse/course/(?P<id>[\w-]+)/?(?:$|[#?])", "https://app.cybrary.it/browse/course/course1", "course1"),
    (r"https?://(?:www\.)?rte\.ie/player/[^/]{2,3}/show/[^/]+/(?P<id>[0-9]+)", "https://www.rte.ie/player/ie/show/show-name/12345", "12345"),
    (r"(?:https?://(?:www\.)?filmon\.com/vod/view/|filmon:)(?P<id>\d+)", "filmon:123", "123"),
    (r"https?://(?:www\.)?ondemandkorea\.com/(?:en/)?player/vod/(?P<id>[a-z0-9-]+)(?:$|#)", "https://www.ondemandkorea.com/player/vod/program", "program"),
]
for pattern, url, expected in cases:
    m = re.match(pattern, url)
    assert m and m.group("id") == expected, (pattern, url)
print(f"{len(cases)} cases ok")
