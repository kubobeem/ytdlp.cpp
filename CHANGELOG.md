# Changelog

Notable changes to ytdlp.cpp, newest first. The section for a version
becomes the GitHub Release notes when its tag is pushed, so add a
`## vX.Y.Z` section here before tagging a release.

## Unreleased

### Added

- Subtitles and thumbnails in the CLI: `--write-subs`,
  `--write-auto-subs`, `--all-subs`, `--sub-langs` (regex, `all`,
  `-lang` exclusion), `--sub-format`, `--list-subs`,
  `--convert-subs`, `--embed-subs`, `--write-thumbnail`,
  `--write-all-thumbnails`, `--list-thumbnails`,
  `--convert-thumbnails`, `--embed-thumbnail` and
  `--skip-download`. Embedding/conversion use ffmpeg.
- `--no-cookies` / `--no-cookies-from-browser`. Username/password,
  netrc and OAuth login options are now refused with an explicit
  message pointing at the cookie options instead of "unknown
  option".

- Windows ffmpeg integration: merge (`bestvideo+bestaudio`), `-x`
  audio conversion (including download-while-converting streaming)
  and the ffmpeg postprocessors (subtitle/thumbnail embed, merger,
  extract-audio) now run on Windows through a native
  `CreateProcessW` process runner with correct command-line
  quoting; a bare `ffmpeg` is also found next to the executable
  (`ffmpeg.exe` beside `yt-dlp.exe`) before `PATH`. Windows
  drive/UNC/backslash paths are no longer mangled by the
  local-path safety prefix.

- YouTube signature/`n` solving: tv_samsung cipher formats and
  web_safari HLS formats are merged into the ios/android_vr
  result (30 -> 37 formats on the reference video). The built-in
  JS interpreter solves classic players; current players are
  solved by running a filtered player harness in deno with no
  permissions granted (skipped when deno is unavailable;
  `YTDLP_CPP_NO_YT_SIG=1` disables).

### Fixed

- JS interpreter: a long operator chain (`1+1+...` x 20000)
  segfaulted in `std::regex` instead of hitting the recursion
  limit; it now throws normally.

- Cookie handling no longer trusts malformed URLs: a crafted URL
  could previously make the jar send another site's cookies, or
  store attacker cookies for a victim domain. `Domain=com`-style
  public-suffix cookies, `Secure` cookies set over plain HTTP, and
  malformed `__Host-`/`__Secure-` cookies are rejected, and cookie
  files are created `0600` and never written through a symlink.
- Downloads are restricted to http/https everywhere, including
  redirects, HLS segments and external downloaders (`file://`,
  `ftp://` and friends are refused). ffmpeg inputs get a minimal
  `-protocol_whitelist` per input kind.
- Request headers are validated before sending, and explicit
  cookies / proxy credentials no longer leak to a different origin
  on redirect.
- Webpage and manifest fetches have a default size cap (counted
  after decompression), and `--max-filesize` is enforced on the
  bytes actually received, including chunked/gzip responses and
  fragment downloads.
- Hostile pages and manifests can no longer crash or hang the
  process: regex matching on huge inputs, deeply nested
  JSON/XML/devalue/JS, and manifest fragment expansion
  (`SegmentTimeline` repeats, `$Number%...d$` widths) are all
  bounded.
- Output files are written via a random temp name and rename, so
  a pre-planted symlink at the destination (including merge and
  `-x` conversion targets) is replaced instead of followed.
- CI actions are pinned to commit SHAs with least-privilege
  permissions.

## v0.1.2 - 2026-12-25

A hardening release. No new features; a round of security and
robustness fixes from external review, verified and fixed in
priority order.

### Fixed

- Path traversal: output paths and archive entries can no longer
  escape the target directory.
- Command injection: arguments passed to external tools (ffmpeg and
  friends) are quoted/validated instead of reaching a shell.
- AES verification: decrypted data is now checked instead of being
  trusted blindly.
- Cookie files are written with restrictive permissions.
- Streaming downloads enforce a memory cap instead of buffering
  without limit.
- Data races found under ThreadSanitizer are fixed; TSan runs clean.
- Various crash and Windows portability fixes.

### Changed

- Releases now ship `SHA256SUMS` next to the Linux tarball and
  Windows zip, so downloads can be verified.
- Full test suite green on Linux and Windows: ctest 143/143.

### Known limitations

- Formats that need signature / n-challenge solving or a PO token
  are dropped.
- No login flow; bring your own cookies with `--cookies` or
  `--cookies-from-browser`.
- No subtitle or thumbnail post-processing.
- Merging and audio extraction need ffmpeg installed.
- Some sites behave differently from upstream yt-dlp.

## v0.1.1 - 2026-12-25

Speed and Windows. Downloads got much faster, and the Windows zip
now runs standalone outside MSYS2.

### Added

- Windows x86_64 zip with the runtime DLLs and a CA bundle next to
  the exe, so HTTPS works without MSYS2 installed.
- `-x` audio extraction (mp3, wav, opus, ... via ffmpeg).
- Update check: at most once a day, the CLI warns on stderr when a
  newer release exists. Disable with `--no-update-check` or
  `YTDLP_CPP_NO_UPDATE_CHECK=1`.

### Changed

- Downloads use parallel Range requests with hedging: a chunk still
  running after ~0.7s is re-requested on a fresh connection and the
  first finisher wins (`YTDLP_CPP_HEDGE_MS=0` disables it).
- Best-audio selection prefers format 251 (opus, 48 kHz), matching
  upstream, instead of 140.

### Performance

Measured on real hardware against yt-dlp on the same machine, same
YouTube video, extraction included, median of interleaved runs:

- `-F` format listing: 18-19x faster
- m4a download: 12-13x faster
- mp4 (merged): 4.9x faster
- mp3 (`-x`): 4.0-4.9x faster
- wav (`-x`): 9.7-11x faster

Absolute numbers move with the network; see the README for the raw
times.

### Known limitations

- Formats that need signature / n-challenge solving or a PO token
  are dropped.
- No login flow; bring your own cookies with `--cookies` or
  `--cookies-from-browser`.
- No subtitle or thumbnail post-processing.
- Merging and audio extraction need ffmpeg installed.
- Some sites behave differently from upstream yt-dlp.

## v0.1.0 - 2026-12-25

First public release: a C++17 port of yt-dlp as a standalone CLI.

### Added

- 1,769 extractors registered, nearly every upstream class.
- YouTube support through Innertube: format listing and downloads.
- CLI compatible with the common yt-dlp flags (`-F`, `-f`, `-j`,
  `-g`, `-s`, `-o`, ...).
- Cookie support: `--cookies` and `--cookies-from-browser`.
- Linux x86_64 binary tarball. OpenSSL is the only build
  dependency; libcurl is dlopened at runtime.

### Known limitations

- Linux binary only; no Windows build yet.
- No `-x` audio extraction yet.
- Formats that need signature / n-challenge solving or a PO token
  are dropped.
- No login flow; bring your own cookies.
- No subtitle or thumbnail post-processing.
- Merging needs ffmpeg installed.
- Some sites behave differently from upstream yt-dlp.
