# ytdlp.cpp

[English](README.md) | 日本語

yt-dlp の C++17 移植。Python 版の抽出器・ダウンローダ・ユーティリティを
そのまま C++ に持ってきたもので、単体の CLI として使える。

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

依存は OpenSSL のみ。実 HTTP 取得は libcurl を dlopen するので、
ビルド時のリンクは不要（無ければ curl コマンドにフォールバックする）。

## Usage

```sh
# 情報表示 + ベストフォーマットをダウンロード
./build/ytdlp-cpp 'https://www.youtube.com/watch?v=...'

# フォーマット一覧
./build/ytdlp-cpp -F URL

# フォーマット指定（マージは ffmpeg が必要）
./build/ytdlp-cpp -f 'bestvideo[height<=720]+bestaudio' URL

# JSON 出力 / URL のみ / シミュレーション
./build/ytdlp-cpp -j URL
./build/ytdlp-cpp -g URL
./build/ytdlp-cpp -s URL

# 出力ファイル名テンプレート
./build/ytdlp-cpp -o '%(title)s [%(id)s].%(ext)s' URL
```

## Status

- 抽出器 1,769 件登録（upstream のほぼ全クラス）
- YouTube は Innertube 経由でフォーマット取得・ダウンロード可
- テストは fixture + Python 版との突き合わせ（oracle）で、実サイトには触らない

## Limitations

- signature / n チャレンジ解決と PO token が必須のフォーマットは落とす
- 字幕・サムネイルの後処理、ログインは未対応
- 一部サイトは upstream と挙動が違う（各抽出器のコメント参照）

## License

yt-dlp 本体と同じく Unlicense。原本は https://github.com/yt-dlp/yt-dlp

## Benchmark

`ytdlp-cpp -F` vs `yt-dlp -F` on the same YouTube video (median of 3):

| | ytdlp.cpp | yt-dlp |
|---|---|---|
| `-F` (format list) | 1.12s | 3.89s |
| `--help` (startup) | 0.01s | 0.59s |

Measured with an -O0 build, so a Release build should be faster still.
Past this point the bottleneck is the network either way.
