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

## More examples

```sh
# Audio only: -x keeps the source audio format as-is;
# --audio-format converts with ffmpeg (and implies -x).
# Supported targets: mp3, wav, m4a, opus, flac, best
./build/ytdlp-cpp -x URL
./build/ytdlp-cpp --audio-format mp3 URL

# Cap the size of each item (1024-based suffixes; the budget
# covers sidecars and both merge parts of one item),
# shorten the socket timeout, or override the User-Agent
./build/ytdlp-cpp --max-filesize 100M URL
./build/ytdlp-cpp --socket-timeout 10 --user-agent 'MyAgent/1.0' URL

# Several URLs at once, a playlist in reverse or shuffled,
# or one URL per line from a file (blank lines and lines
# starting with # or ; are ignored; "-" reads stdin)
./build/ytdlp-cpp URL1 URL2 URL3
./build/ytdlp-cpp --playlist-reverse PLAYLIST_URL
./build/ytdlp-cpp --playlist-random PLAYLIST_URL
./build/ytdlp-cpp --batch-file urls.txt
./build/ytdlp-cpp --batch-file - < urls.txt

# Wait between URLs (with --max-sleep-interval, each wait is
# a random value between the two)
./build/ytdlp-cpp --sleep-interval 5 --max-sleep-interval 15 \
    --batch-file urls.txt

# Search instead of a URL (ytsearch: = first hit only,
# ytsearch5: = up to five)
./build/ytdlp-cpp 'ytsearch:lofi beats'
./build/ytdlp-cpp -x 'ytsearch5:lofi beats'

# Inspect without downloading
./build/ytdlp-cpp --get-title --get-id --get-duration URL
./build/ytdlp-cpp --get-filename -o '%(uploader)s/%(title)s.%(ext)s' URL
./build/ytdlp-cpp --dump-single-json PLAYLIST_URL  # one JSON per entry
./build/ytdlp-cpp --list-extractors
./build/ytdlp-cpp --help        # every option the CLI accepts
./build/ytdlp-cpp --version

# Format specs: b/w/bv/ba are short for best/worst/
# bestvideo/bestaudio, "/" is a fallback chain, and
# [field op value] filters can be stacked. Numeric fields:
# height, width, tbr, vbr, abr, fps, filesize, asr.
# Other fields compare as strings with = and !=
./build/ytdlp-cpp -f 'bv[height<=1080][ext=mp4]+ba/b[height<=720]' URL
./build/ytdlp-cpp -f 137+140 URL   # format_ids from -F

# Output templates: directories in the template are created,
# %(field).50s truncates, %% is a literal %, and a field the
# site did not provide becomes NA
./build/ytdlp-cpp -o '%(uploader)s/%(upload_date)s %(title).50s [%(id)s].%(ext)s' URL
```

## FAQ

**Do I need ffmpeg?**
Only for merging separate video+audio formats, converting
audio (`--audio-format`), converting subtitles/thumbnails,
and embedding subtitles or cover art. Downloading a single
format, `-x` without conversion, and writing subtitle or
thumbnail sidecar files work without it. If a merge cannot
run, the video-only file is kept and a warning is printed;
audio conversion instead fails with an error.

**It says the file "has already been downloaded".**
The output file exists, so the download is skipped. Pass
`--force-overwrites` to download it again. (With
`--audio-format`, an existing file in a different format is
converted in place instead of being re-downloaded.)

**The site asks me to sign in / confirm my age.**
Log in in your browser, then pass its cookies:
`--cookies-from-browser chrome` (also chromium, firefox,
brave, edge, opera, vivaldi, whale, safari; append
`:PROFILE` to pick a profile), or export a Netscape
`cookies.txt` and pass `--cookies cookies.txt`. The cookie
file is written back with any updated cookies after the run.
If it still refuses, the cookies are probably expired or
from an account without access; export fresh ones.

**A yt-dlp option I use is rejected as unknown.**
The CLI implements a subset of yt-dlp's options; anything
else is an error (exit code 2) rather than being silently
ignored. `--help` lists exactly what is accepted. The CLI
also does not read a `yt-dlp.conf` config file, so put
options you always use in a shell alias or wrapper script.
For options that parse but do nothing yet, see
"Known divergences" at the end of this README.

**Can it download a direct file or an HLS stream?**
Yes: direct HTTP(S) files and HLS VOD (including AES-128)
are downloaded natively, with or without a site extractor.
Live HLS streams are not supported yet and fail with an
explicit error.

**One URL in a batch failed. Did the rest run?**
Yes. Each URL is processed in turn, failures are reported
per URL, and the exit code is non-zero if any of them
failed. The same applies to playlist entries.

**Why does my filename contain `NA`?**
The output template referenced a field the site did not
provide for that item (for example `%(uploader)s` on a site
with no uploader). Drop the field from `-o`, or check what
is available with `-j`.

## Update check

Once a day at most, the CLI asks the GitHub Releases API whether a newer
version exists and prints a warning to stderr if so (result cached in
`~/.cache/yt-dlp/ytdlp-cpp/version-check`, under the `--cache-dir` root;
failures are silent). Disable it with
`--no-update-check` or `YTDLP_CPP_NO_UPDATE_CHECK=1`. `--version` prints
the embedded version. `--update` (or `-U`) downloads the latest
release archive for this platform (linux-x86_64, linux-arm64 or
windows-x86_64), verifies it against the release's `SHA256SUMS`
(fail-closed: no checksum entry or a mismatch aborts), and saves
the verified archive in the current directory; extract it over
your install to finish. Automatic in-place replacement of the
running binary is not done.

## Status

- 1,769 extractors registered (nearly every upstream class)
- YouTube works through Innertube: format listing and downloads
- Tests run against fixtures and the Python version as an oracle;
  they never touch real sites

## Limitations

- Some formats that need a PO token are dropped
- Login is cookie-based only (`--cookies` / `--cookies-from-browser`).
  Username/password, netrc and OAuth login are not supported; log in
  in your browser and pass its cookies instead. YouTube
  login-required keywords (`:ytfav`, `:ytsubs`, `:ythistory`,
  `:ytnotif`) check for YouTube account cookies and error with the
  upstream hint when absent, and `--mark-watched` sends the
  videostats requests when cookies are passed (it warns instead of
  silently doing nothing when they are not)
- Subtitle/thumbnail embedding and conversion need ffmpeg;
  json3/srv subtitle formats cannot be embedded (use
  `--sub-format vtt` or `--convert-subs srt`)
- Some sites differ from upstream (see the comments in each extractor)
- `--cache-dir` / `--no-cache-dir` / `--rm-cache-dir` are wired
  (last of `--cache-dir`/`--no-cache-dir` wins, as upstream), but
  most extractor disk-cache consumers are not ported yet (e.g.
  AdobePass keeps its cache in memory), so the options currently
  affect the YouTube player cache and the update-check cache.
  `--rm-cache-dir` refuses roots upstream would delete when they do
  not look like a cache dir (system dirs, `$HOME`, a bare `.cache`,
  a symlinked root, a root ending in `.`/`..`)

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

--add-metadata / --add-chapters /
--embed-info-json, --split-chapters, --remux-video,
--recode-video and --concat-playlist run as postprocessors
after download (split-chapters and SponsorBlock removal honor
--force-keyframes-at-cuts), and --load-info-json,
--exec-before-download and --print-traffic are wired.
--js-runtimes selects the external
sig/n solver runtime (deno > node > quickjs, sandboxed; bun is
not used because it has no sandbox options and the solver runs
untrusted player code), and --no-js-runtimes disables it.
--remote-components is consumed by the YouTube challenge solver:
unsupported values warn and drop (upstream
_clean_remote_components), and ejs:github allows fetching the
minified EJS solver scripts from the yt-dlp/ejs GitHub release
when the built-in interpreter and generated harness leave
challenges unsolved; fetched/cached scripts run only after
version and pinned SHA3-512 hash verification (cache section
challenge-solver, as upstream), and verification or download
failures warn explicitly. ejs:npm is rejected with an explicit
error: the solver runs sandboxed without network/npm access and
the npm packages have no pinned integrity hashes in this build.
--xff with a CIDR block or
country code injects X-Forwarded-For into native requests and
params http_headers (an explicit --add-headers X-Forwarded-For
wins, upstream-style; the fake address is deterministic,
network+1, where upstream picks a random address in the block).
Extractor _GEO_COUNTRIES auto-selection is not ported, so
--geo-bypass alone fakes no address and --no-geo-bypass only
suppresses the --xff value it replaces. --enable-file-urls
enables file:///absolute/path (and file://localhost/...) in the
native fetch/download paths as well as external downloaders;
http(s) redirects to file:// and file:// segments in manifests
stay rejected.
SponsorBlock is wired: --sponsorblock-mark
/ --sponsorblock-remove fetch segments from --sponsorblock-api
(8 MiB reply cap, fail-closed on fetch/parse errors; an HTTP 404
from the API is reported as a fetch failure rather than "no
segments") and ModifyChapters cuts remove segments after
download; mark chapters are embedded when --add-chapters (or
--add-metadata) runs the metadata postprocessor. With
--download-sections, sidecar embedding and SponsorBlock removal
are skipped for the section files. --sleep-requests throttling is applied by the
HTTP session to fetch, get_bytes, download_file/download_stream
(each chunk/hedge attempt), retries, and internal redirect
hops. Successive external-downloader launches are also spaced
by the interval, but requests made inside the external tool
(its own redirects/retries) and the update check are not
covered. --download-sections cuts ranges with ffmpeg stream
copy after downloading the full file (upstream fetches only the
section), so cuts snap to keyframes and spend full bandwidth.
The CLI download path has no .part resume: --continue skips an
existing destination and --no-continue re-downloads it; an
existing "<dest>.part" produces an explicit warning and a
re-download from scratch (the .part is left untouched).
Partial resume exists only in the library downloaders
(continuedl).

TLS fingerprint impersonation is not supported in this build
(curl_cffi/curl-impersonate is not linked): --list-impersonate-targets
reports that no targets are available, and --impersonate is rejected
with an explicit error instead of being silently ignored.

Retry/rate options (-R/--retries, --fragment-retries,
--file-access-retries, --extractor-retries, --retry-sleep,
-r/--limit-rate, --throttled-rate, -N/--concurrent-fragments)
are parsed with upstream numeric validation and recorded in
downloader/extractor params (defaults included), so the
library downloaders honour them. Explicit values are also
consumed by the CLI's own direct download paths: file
downloads retry whole-transfer (--retries/--retry-sleep http),
fragment/segment fetches retry (--fragment-retries), the
extraction fetcher retries (--extractor-retries), transfers
are paced by -r/--limit-rate, and --throttled-rate fails a
file, fragment or streamed transfer whose average speed is
below the rate (streamed bytes already sunk cannot be
retried). Explicit values likewise reach external downloaders
as params (curl --retry/--limit-rate, aria2c limit, fragment
retries, retry-sleep). Defaults are not imposed on the CLI
direct paths. Constant --retry-sleep values are evaluated by
the library downloaders and linear=/exp= expressions by the
CLI wrap; in params, varying expressions are recorded as a
spec. Retry counts (including "infinite") are capped at
2147483647 in params but clamped to 20 (file-access 100) on
the CLI direct/external paths, rates at INT64_MAX, and
--retry-sleep numbers at 86400 seconds (an explicit error
above that), where upstream accepts arbitrary magnitudes.
--file-access-retries only reaches the library downloaders
(the CLI's own file writes are not retried), and
--retry-sleep file_access:... is an explicit error.

--downloader/--downloader-args (and --hls-prefer-native/
--hls-prefer-ffmpeg) are wired into the CLI media download
paths. Divergences from yt-dlp: a downloader named for a
protocol it cannot handle, or one that is not installed, is an
explicit error instead of a silent native fallback (a default
downloader that cannot handle m3u8/dash still falls through to
native, as upstream); external tools only fetch http/https
(ffmpeg also m3u8/rtmp/dash), so ftp: formats fail explicitly;
subtitle/thumbnail sidecars are still fetched natively.

RTMP/RTMPE formats are downloaded by delegating to ffmpeg
(upstream uses rtmpdump), so ffmpeg must be installed. The
delegation keeps the max-filesize cap and shared download
budget, but refuses explicitly instead of silently dropping
what it cannot honour: resuming a partial `.part` file
(delete it or use `--no-continue` to restart), `rtmp_conn`
connect entries and URL userinfo (they may carry auth
tickets/credentials and ffmpeg only takes them in argv,
visible to other local users), a configured `--proxy`
(ffmpeg does not proxy RTMP), and an `rtmp_protocol` that
disagrees with the URL scheme. `rtmp_real_time` maps to
ffmpeg's `-re`.

--user-agent/--referer/--add-headers are wired to every request
(request headers win; --user-agent/--referer win over a same-name
--add-headers entry); a Cookie passed via --add-headers is scoped
to the input URL hosts in the cookie jar instead of being sent
unscoped, and header values containing control characters are
rejected at parse time.

Limits (--min-filesize, --min-views, --max-views, --age-limit,
--max-downloads, --break-per-input) are wired, with these
residual divergences: size values round half away from zero
(upstream Python round() is banker's rounding, so 0.5/2.5/4.5
differ by one byte), surrounding whitespace in a size value is
trimmed and accepted, and size/integer values outside int64 are
an explicit error instead of upstream arbitrary precision.
--min-filesize also checks the transferred byte count on
HLS/fragment/unknown-length downloads, which upstream lets
through when no Content-Length is known.

Options wired by the cli-wire modules where the CLI previously had
no consumer (--buffer-size, --http-chunk-size, --playlist-items /
--playlist-start / --playlist-end, --flat-playlist, --lazy-playlist,
--skip-playlist-after-errors, --ignore-errors, --autonumber-size /
--autonumber-start, --output-na-placeholder, --part/--no-part,
--mtime/--no-mtime, --id, --prefer-insecure, --video-password and
the --ap-* params) are honoured or, where no consumer exists in
this build (--no-part, --mtime, client certificates), rejected
with an explicit error instead of being silently ignored.
--no-check-certificates and --legacy-server-connect are
rejected with an explicit error (certificate verification is
always on; unsafe legacy TLS renegotiation cannot be enabled),
and --extractor-descriptions prints extractor keys only (no
description text is ported yet).

Format sorting (-S/--format-sort, --format-sort-reset,
--format-sort-force/--S-force, --no-format-sort-force) is wired:
when a user sort order or force is given, formats are ordered
with the upstream FormatSorter semantics (including the
extractor's _format_sort_fields) before listing, JSON output
and selection. Without -S/force the CLI keeps its own score
ranking for listing/selection instead of the upstream default
sort order, so extractor sort fields alone do not reorder the
CLI paths (the library YoutubeDL path always sorts upstream).
