# ytdlp.cpp

English | [日本語](README.ja.md)

A C++17 port of yt-dlp. The extractors, downloaders and utilities from the
Python version, brought over as-is, usable as a standalone CLI.

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

OpenSSL is the only build dependency. Real HTTP fetching dlopens libcurl,
so there is no link-time dependency on it (it falls back to the curl
command when libcurl is absent).

## Usage

```sh
# Show info and download the best format
./build/ytdlp-cpp 'https://www.youtube.com/watch?v=...'

# List formats
./build/ytdlp-cpp -F URL

# Pick a format (merging needs ffmpeg)
./build/ytdlp-cpp -f 'bestvideo[height<=720]+bestaudio' URL

# JSON output / URL only / simulate
./build/ytdlp-cpp -j URL
./build/ytdlp-cpp -g URL
./build/ytdlp-cpp -s URL

# Output filename template
./build/ytdlp-cpp -o '%(title)s [%(id)s].%(ext)s' URL
```

## Update check

Once a day at most, the CLI asks the GitHub Releases API whether a newer
version exists and prints a warning to stderr if so (result cached in
`~/.cache/ytdlp-cpp/version-check`; failures are silent). Disable it with
`--no-update-check` or `YTDLP_CPP_NO_UPDATE_CHECK=1`. `--version` prints
the embedded version.

## Status

- 1,769 extractors registered (nearly every upstream class)
- YouTube works through Innertube: format listing and downloads
- Tests run against fixtures and the Python version as an oracle;
  they never touch real sites

## Limitations

- Formats that need signature / n-challenge solving or a PO token are dropped
- No subtitle/thumbnail post-processing, no login
- Some sites differ from upstream (see the comments in each extractor)

## License

Unlicense, same as yt-dlp itself. Upstream: https://github.com/yt-dlp/yt-dlp

## Benchmark

Same YouTube video, extraction included, Release build (`-O3` + LTO),
interleaved runs on 2026-12-25 (median of 9 runs for ytdlp.cpp,
6 for yt-dlp; version-check cache warm):

| | ytdlp.cpp | yt-dlp |
|---|---|---|
| `-F` (format list) | 0.46s | 2.38s |
| `--help` (startup) | 0.00s | 0.20s |
| mp4 (`-f 134+140`, merged) | 9.5s | 15.4s |
| m4a (`-f 140`) | 2.7s | 5.7s |
| mp3 (`-x --audio-format mp3`) | 8.7s | 8.4s |
| wav (`-x --audio-format wav`) | 7.2s | 5.0s |

The m4a row was re-measured after adding chunk hedging (below):
median of 6 interleaved runs, 2.65s (best 2.31s, worst 5.86s),
against 7.47s median with hedging disabled in the same sweep.
The other download rows predate hedging and are due a re-run.

Windows, measured on a real Windows machine (2026-12-25,
packaged zip vs yt-dlp on the same machine):

| | ytdlp.cpp | yt-dlp | vs yt-dlp |
|---|---|---|---|
| startup | | | 54x faster |
| `-F` (format list) | | | 19x faster |
| m4a | | | 12x faster |
| mp4 | | | 4.9x faster |
| mp3 (`-x --audio-format mp3`) | 2.61s | 12.66s | 4.9x faster |
| wav (`-x --audio-format wav`) | 1.00s | 11.10s | 11x faster |

Note on the `-x` rows (both tables): when they were measured,
ytdlp.cpp's bestaudio picked format 140 (m4a, 44.1 kHz) while
yt-dlp picked 251 (opus, 48 kHz), so the conversion inputs
differed. Format selection has since been fixed to prefer 251
like upstream. Re-measured on Linux under matched conditions
(both 251, median of 3 interleaved runs, 2026-12-25): mp3
5.36s vs 13.10s, wav 3.66s vs 5.48s. The Windows mp3/wav rows
above predate the fix and are due a re-run. No resampling is
forced either way: mp3/wav output keeps the source sample
rate (48 kHz from 251).

Download times are bimodal: googlevideo throttles individual
connections at random, so a run either lands near the best case
(mp4 5.8s, m4a 2.5s, mp3 3.6s, wav 2.4s in these runs) or waits on
one throttled chunk. The downloader therefore hedges slow chunks:
once every chunk is claimed, a chunk still running after ~0.7s is
re-requested on a fresh connection and the first finisher wins
(`YTDLP_CPP_HEDGE_MS=0` disables it). That cuts most of the
throttled tail, but a run where every connection is throttled
still lands near the old slow mode; absolute numbers move with
the network and with how much you have downloaded recently.
