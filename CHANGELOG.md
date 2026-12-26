# Changelog

Notable changes to ytdlp.cpp, newest first. The section for a version
becomes the GitHub Release notes when its tag is pushed, so add a
`## vX.Y.Z` section here before tagging a release.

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
