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

# 字幕とサムネイルをメディアファイルの横に保存
./build/ytdlp-cpp --write-subs --write-auto-subs --sub-langs 'en.*,ja' \
    --sub-format 'srt/vtt/best' --write-thumbnail URL
./build/ytdlp-cpp --list-subs URL        # --list-thumbnails も可
./build/ytdlp-cpp --skip-download --write-subs URL   # サイドカーのみ

# 字幕・カバーアートの埋め込み（ffmpeg が必要）
./build/ytdlp-cpp --embed-subs --embed-thumbnail URL

# ログイン必須コンテンツ: ブラウザのセッション cookie を渡す
./build/ytdlp-cpp --cookies-from-browser chrome URL
./build/ytdlp-cpp --cookies cookies.txt URL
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

- PO token が必須の一部フォーマットは落とす
- ログインは cookie 方式のみ（`--cookies` / `--cookies-from-browser`）。
  ユーザー名/パスワード、netrc、OAuth ログインは未対応。ブラウザで
  ログインして、その cookie を渡すこと
- 字幕・サムネイルの埋め込みと変換には ffmpeg が必要。json3/srv 形式の
  字幕は埋め込めない（`--sub-format vtt` か `--convert-subs srt` を使う）
- 一部サイトは upstream と挙動が違う（各抽出器のコメント参照）

## License

yt-dlp 本体と同じく Unlicense。原本は https://github.com/yt-dlp/yt-dlp

## Benchmark

実機で本家yt-dlpと同一マシン・同一YouTube動画、抽出込み、
交互実行の中央値（2026-12-25）。

WSL（Debian 13）:

| | ytdlp.cpp | yt-dlp | 本家比 |
|---|---|---|---|
| `-F`（フォーマット一覧） | 0.28s | 4.99s | 18倍 |
| m4a | 0.81s | 10.24s | 13倍 |
| mp4（マージ） | 2.41s | 11.81s | 4.9倍 |
| mp3（`-x --audio-format mp3`） | 3.32s | 13.21s | 4.0倍 |
| wav（`-x --audio-format wav`） | 1.19s | 11.58s | 9.7倍 |

Windows（配布zip）:

| | ytdlp.cpp | yt-dlp | 本家比 |
|---|---|---|---|
| 起動 | 0.027s | 1.44s | 54倍 |
| `-F`（フォーマット一覧） | 0.28s | 5.32s | 19倍 |
| m4a | 0.87s | 10.81s | 12倍 |
| mp4 | 2.37s | 11.52s | 4.9倍 |
| mp3（`-x --audio-format mp3`） | 2.61s | 12.66s | 4.9倍 |
| wav（`-x --audio-format wav`） | 1.00s | 11.10s | 11倍 |

`-x`行の注記: 計測時はytdlp.cppのbestaudioが140（m4a、
44.1kHz）、本家が251（opus、48kHz）で入力が違っていた。
選択は本家同様251優先に修正済みで、同条件再実測でも
ytdlp.cppが速い。リサンプルは強制せず、mp3/wav出力は
元のサンプルレートを保つ。

ダウンロードは並列Range＋hedging（全チャンク割当後、約0.7秒
超えたチャンクを別接続で再要求し先着採用、
`YTDLP_CPP_HEDGE_MS=0`で無効）で、googlevideoの接続単位
スロットルの尾を切る。絶対値は回線で動く。
