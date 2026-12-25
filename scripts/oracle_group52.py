#!/usr/bin/env python3
"""Oracle checks for group52 patterns."""
import re
cases = [
    (r"https?://(?:www\.)?1tv\.ru/live", "https://www.1tv.ru/live", None),
    (r"https?://(?:www\.)?kika\.de/[\w/-]+/videos/(?P<id>[a-z-]+\d+)", "https://www.kika.de/show/videos/video-1", "video-1"),
    (r"(?:https?://pilot\.wp\.pl/tv/?#|wppilot:)(?P<id>[a-z\d-]+)", "wppilot:channel", "channel"),
    (r"https?://(?:www\.)?fancode\.com/video/(?P<id>[0-9]+)\b", "https://www.fancode.com/video/123", "123"),
]
for pattern, url, expected in cases:
    m = re.match(pattern, url)
    assert m, (pattern, url)
    if expected is not None:
        assert m.group("id") == expected, (pattern, url)
print(f"{len(cases)} cases ok")
