# ytdlp.cpp

English | [日本語](README.ja.md)

A C++17 port of yt-dlp. The extractors, downloaders and utilities from the
Python version, brought over as-is, usable as a standalone CLI.

## Install

Linux (x86_64 / arm64) and Termux:

```sh
curl -fsSL https://raw.githubusercontent.com/kubobeem/ytdlp.cpp/main/install.sh | sh
```

On Linux this downloads the latest release tarball, verifies its
sha256, and installs into `~/.local/bin`. On Termux it downloads the
`termux-aarch64` tarball (cross-built for Android's bionic libc,
since the glibc Linux builds do not run there), installs the
runtime pieces (`libcurl`, `ffmpeg`) with `pkg`, and puts the
binary in `$PREFIX/bin`.

Windows (PowerShell):

```powershell
irm https://raw.githubusercontent.com/kubobeem/ytdlp.cpp/main/install.ps1 | iex
```

This downloads the latest release zip, verifies its sha256, unpacks
it into `%LOCALAPPDATA%\ytdlp-cpp`, and adds that to your user PATH.

Or with winget (package submission
[under review](https://github.com/microsoft/winget-pkgs/pull/521032)):

```powershell
winget install kubobeem.ytdlp.cpp
```

Manual downloads are on the
[releases page](https://github.com/kubobeem/ytdlp.cpp/releases).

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

# Interactive mode: enter a URL, pick a format, download
./build/ytdlp-cpp --tui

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

# Subtitles and thumbnail next to the media file
./build/ytdlp-cpp --write-subs --write-auto-subs --sub-langs 'en.*,ja' \
    --sub-format 'srt/vtt/best' --write-thumbnail URL
./build/ytdlp-cpp --list-subs URL        # or --list-thumbnails
./build/ytdlp-cpp --skip-download --write-subs URL   # sidecars only

# Embed subtitles / cover art (needs ffmpeg)
./build/ytdlp-cpp --embed-subs --embed-thumbnail URL

# Login-required content: pass your browser session cookies
./build/ytdlp-cpp --cookies-from-browser chrome URL
./build/ytdlp-cpp --cookies cookies.txt URL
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

- Some formats that need a PO token are dropped
- Login is cookie-based only (`--cookies` / `--cookies-from-browser`).
  Username/password, netrc and OAuth login are not supported; log in
  in your browser and pass its cookies instead
- Subtitle/thumbnail embedding and conversion need ffmpeg;
  json3/srv subtitle formats cannot be embedded (use
  `--sub-format vtt` or `--convert-subs srt`)
- Some sites differ from upstream (see the comments in each extractor)

## License

Unlicense, same as yt-dlp itself. Upstream: https://github.com/yt-dlp/yt-dlp

## Benchmark

Measured on real hardware against yt-dlp on the same machine,
same YouTube video, extraction included, interleaved runs,
median (2026-12-25).

WSL (Debian 13):

| | ytdlp.cpp | yt-dlp | vs yt-dlp |
|---|---|---|---|
| `-F` (format list) | 0.28s | 4.99s | 18x faster |
| m4a | 0.81s | 10.24s | 13x faster |
| mp4 (merged) | 2.41s | 11.81s | 4.9x faster |
| mp3 (`-x --audio-format mp3`) | 3.32s | 13.21s | 4.0x faster |
| wav (`-x --audio-format wav`) | 1.19s | 11.58s | 9.7x faster |

Windows (packaged zip):

| | ytdlp.cpp | yt-dlp | vs yt-dlp |
|---|---|---|---|
| startup | 0.027s | 1.44s | 54x faster |
| `-F` (format list) | 0.28s | 5.32s | 19x faster |
| m4a | 0.87s | 10.81s | 12x faster |
| mp4 | 2.37s | 11.52s | 4.9x faster |
| mp3 (`-x --audio-format mp3`) | 2.61s | 12.66s | 4.9x faster |
| wav (`-x --audio-format wav`) | 1.00s | 11.10s | 11x faster |

Note on the `-x` rows: when they were measured, ytdlp.cpp's
bestaudio picked format 140 (m4a, 44.1 kHz) while yt-dlp picked
251 (opus, 48 kHz), so the conversion inputs differed. Format
selection has since been fixed to prefer 251 like upstream, and
matched-condition re-measurement (both 251) still shows
ytdlp.cpp ahead. No resampling is forced: mp3/wav output keeps
the source sample rate.

Downloads use parallel Range requests with hedging: once every
chunk is claimed, a chunk still running after ~0.7s is
re-requested on a fresh connection and the first finisher wins
(`YTDLP_CPP_HEDGE_MS=0` disables it), which cuts the tail when
googlevideo throttles individual connections. Absolute numbers
move with the network.

## Known divergences (params-only options)

The following options are parsed and recorded in params but their
consumer side is not yet implemented, so they currently have no
effect: --add-metadata, --add-chapters, --embed-info-json,
--split-chapters, --remux-video, --recode-video,
--concat-playlist, --load-info-json, --update,
--download-sections (range cutting), --exec-before-download,
--js-runtimes, --remote-components, --print-traffic,
--legacy-server-connect. SponsorBlock categories and segment
filtering are implemented as pure helpers; fetching segments is
not yet wired. --sleep-requests throttling applies to the CLI
fetch path only, not to download_file/get_bytes or internal
redirects.
