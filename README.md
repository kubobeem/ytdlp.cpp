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

`ytdlp-cpp -F` vs `yt-dlp -F` on the same YouTube video (median of 3):

| | ytdlp.cpp | yt-dlp |
|---|---|---|
| `-F` (format list) | 1.12s | 3.89s |
| `--help` (startup) | 0.01s | 0.59s |

Measured with an -O0 build, so a Release build should be faster still.
Past this point the bottleneck is the network either way.

Downloads of the same video, extraction included (median of 3, -O0 build;
parallel Range chunks):

| | ytdlp.cpp | yt-dlp |
|---|---|---|
| mp4 (`-f 134+140`, merged) | 8.2s | 13.1s |
| m4a (`-f 140`) | 4.3s | 5.9s |
| mp3 (`-x --audio-format mp3`) | 7.4s | 7.6s |
| wav (`-x --audio-format wav`) | 4.8s | 5.9s |

googlevideo throttles per connection, so absolute numbers move around
with the network; the parallel downloader mainly removes the
single-connection ceiling.
