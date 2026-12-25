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

## Update check

1日1回まで、GitHub Releases APIで新しいバージョンがないか確認し、
あればstderrに警告を出す（結果は`~/.cache/ytdlp-cpp/version-check`に
キャッシュ、失敗時は無言）。`--no-update-check`か
`YTDLP_CPP_NO_UPDATE_CHECK=1`で無効化できる。`--version`は埋め込み
バージョンを表示する。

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

同じYouTube動画、抽出込み、Releaseビルド（`-O3`+LTO）、
2026-12-25に交互実行（ytdlp.cppは9回、yt-dlpは6回の中央値、
バージョン確認キャッシュ有効時）:

| | ytdlp.cpp | yt-dlp |
|---|---|---|
| `-F`（フォーマット一覧） | 0.46s | 2.38s |
| `--help`（起動） | 0.00s | 0.20s |
| mp4（`-f 134+140`、マージ） | 9.5s | 15.4s |
| m4a（`-f 140`） | 2.7s | 5.7s |
| mp3（`-x --audio-format mp3`） | 8.7s | 8.4s |
| wav（`-x --audio-format wav`） | 7.2s | 5.0s |

m4aの行はチャンクhedging（下記）追加後に再実測した値で、
交互実行6回の中央値2.65s（最速2.31s、最遅5.86s）。同じスイープで
hedging無効時は中央値7.47sだった。他のダウンロード行は
hedging追加前の値で、再実測待ち。

Windows実機での実測（2026-12-25、配布zipと本家yt-dlpを
同じマシンで比較）:

| | ytdlp.cpp | yt-dlp | 本家比 |
|---|---|---|---|
| 起動 | | | 54倍 |
| `-F`（フォーマット一覧） | | | 19倍 |
| m4a | | | 12倍 |
| mp4 | | | 4.9倍 |
| mp3（`-x --audio-format mp3`） | 2.61s | 12.66s | 4.9倍 |
| wav（`-x --audio-format wav`） | 1.00s | 11.10s | 11倍 |

`-x`行の条件注記（両表共通）: 実測時点ではytdlp.cppの
bestaudioが140（m4a、44.1kHz）、本家が251（opus、48kHz）を
選んでいて、変換の入力が違っていた。現在は本家と同じく
251を優先するよう修正済み。Linuxで同条件（両方251、交互
3回の中央値、2026-12-25）で再実測するとmp3 5.36s対13.10s、
wav 3.66s対5.48s。上のWindows mp3/wav行は修正前の値で、
再実測待ち。どちらもサンプルレート変換は強制しないので、
mp3/wav出力は元音声のレート（251なら48kHz）のままになる。

ダウンロード時間は二峰性になる。googlevideoが接続ごとにランダムに
スロットルするため、最速ケース（今回の実測でmp4 5.8s、m4a 2.5s、
mp3 3.6s、wav 2.4s）に寄るか、スロットルされた1チャンク待ちに
なる。そこで遅いチャンクをhedgingする。全チャンクが割り当て済みの
状態で約0.7sを超えたチャンクを別接続で再要求し、先に終わった方を
採用する（`YTDLP_CPP_HEDGE_MS=0`で無効化）。スロットルされた尾の
大半はこれで切れるが、全接続がスロットルされる実行は従来の遅い
モードに寄る。絶対値はネットワーク状況や直近のダウンロード量で動く。
