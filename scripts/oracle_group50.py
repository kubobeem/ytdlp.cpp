#!/usr/bin/env python3
"""Oracle checks for group50 patterns (egghead, showroom, itprotv, freetv, cineverse)."""
import re
cases = [
    (r"https?://(?:app\.)?egghead\.io/(?:course|playlist)s/(?P<id>[^/?#&]+)", "https://egghead.io/courses/course1", "course1"),
    (r"https?://(?:app\.)?egghead\.io/(?:api/v1/)?lessons/(?P<id>[^/?#&]+)", "https://egghead.io/lessons/lesson1", "lesson1"),
    (r"https?://(?:www\.)?showroom-live\.com/r/(?P<id>[\w-]+)", "https://www.showroom-live.com/r/room1", "room1"),
    (r"https?://app\.itpro\.tv/course/(?P<id>[\w-]+)/?(?:$|[#?])", "https://app.itpro.tv/course/course1", "course1"),
    (r"https?://(?:www\.)?freetv\.com/peliculas/(?P<id>[^/]+)", "https://www.freetv.com/peliculas/movie1", "movie1"),
]
for pattern, url, expected in cases:
    m = re.match(pattern, url)
    assert m and m.group("id") == expected, (pattern, url)
print(f"{len(cases)} cases ok")
