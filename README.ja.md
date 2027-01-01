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

## 使用例（応用）

```sh
# 音声のみ: -x は元の音声フォーマットのまま保存。
# --audio-format は ffmpeg で変換する（-x を含む）。
# 変換先: mp3, wav, m4a, opus, flac, best
./build/ytdlp-cpp -x URL
./build/ytdlp-cpp --audio-format mp3 URL

# 1アイテムあたりのサイズ上限（1024基準の接尾辞。
# サイドカーとマージ両パートも同じ予算に含まれる）、
# ソケットタイムアウト短縮、User-Agent 上書き
./build/ytdlp-cpp --max-filesize 100M URL
./build/ytdlp-cpp --socket-timeout 10 --user-agent 'MyAgent/1.0' URL

# 複数URL、プレイリストの逆順・シャッフル、
# 1行1URLのファイル（空行と # / ; で始まる行は無視。
# "-" は標準入力）
./build/ytdlp-cpp URL1 URL2 URL3
./build/ytdlp-cpp --playlist-reverse PLAYLIST_URL
./build/ytdlp-cpp --playlist-random PLAYLIST_URL
./build/ytdlp-cpp --batch-file urls.txt
./build/ytdlp-cpp --batch-file - < urls.txt

# URL間に待ちを入れる（--max-sleep-interval 併用時は
# 2値の間のランダムな待ちになる）
./build/ytdlp-cpp --sleep-interval 5 --max-sleep-interval 15 \
    --batch-file urls.txt

# URLの代わりに検索（ytsearch: は先頭1件、
# ytsearch5: は最大5件）
./build/ytdlp-cpp 'ytsearch:lofi beats'
./build/ytdlp-cpp -x 'ytsearch5:lofi beats'

# ダウンロードせずに確認
./build/ytdlp-cpp --get-title --get-id --get-duration URL
./build/ytdlp-cpp --get-filename -o '%(uploader)s/%(title)s.%(ext)s' URL
./build/ytdlp-cpp --dump-single-json PLAYLIST_URL  # エントリごとに1 JSON
./build/ytdlp-cpp --list-extractors
./build/ytdlp-cpp --help        # CLI が受け付ける全オプション
./build/ytdlp-cpp --version

# フォーマット指定: b/w/bv/ba は best/worst/
# bestvideo/bestaudio の略、"/" はフォールバック、
# [field op value] フィルタは重ねられる。数値フィールド:
# height, width, tbr, vbr, abr, fps, filesize, asr。
# それ以外は = と != の文字列比較
./build/ytdlp-cpp -f 'bv[height<=1080][ext=mp4]+ba/b[height<=720]' URL
./build/ytdlp-cpp -f 137+140 URL   # -F で見た format_id

# 出力テンプレート: テンプレート内のディレクトリは
# 自動作成、%(field).50s で切り詰め、%% はリテラルの %、
# サイトが提供しないフィールドは NA になる
./build/ytdlp-cpp -o '%(uploader)s/%(upload_date)s %(title).50s [%(id)s].%(ext)s' URL
```

## FAQ

**ffmpeg は必要？**
映像+音声の別フォーマットのマージ、音声変換
（`--audio-format`）、字幕・サムネイルの変換、字幕や
カバーアートの埋め込みにだけ必要。単一フォーマットの
ダウンロード、変換なしの `-x`、字幕・サムネイルの
サイドカー保存は ffmpeg なしで動く。マージできない
場合は映像のみのファイルを残して警告を出す。音声変換は
代わりにエラーで失敗する。

**「has already been downloaded」と出る**
出力ファイルが既にあるためダウンロードをスキップして
いる。再ダウンロードは `--force-overwrites`。
（`--audio-format` 指定時、別フォーマットの既存ファイルは
再ダウンロードせずその場で変換される。）

**ログイン / 年齢確認を求められる**
ブラウザでログインしてから、その cookie を渡す:
`--cookies-from-browser chrome`（chromium、firefox、
brave、edge、opera、vivaldi、whale、safari も可。
`:PROFILE` でプロファイル指定）、または Netscape 形式の
`cookies.txt` を書き出して `--cookies cookies.txt`。
cookie ファイルは実行後に更新分を書き戻す。それでも
拒否される場合は cookie の期限切れか、アクセス権のない
アカウントの可能性が高いので、新しく書き出し直すこと。

**使っている yt-dlp のオプションが unknown と言われる**
CLI は yt-dlp のオプションの一部だけを実装しており、
それ以外は黙って無視せずエラー（終了コード2）になる。
受け付けるものは `--help` が正確な一覧。CLI は
`yt-dlp.conf` 設定ファイルも読まないので、常時使う
オプションはシェルのエイリアスやラッパースクリプトに
入れること。パースは通るがまだ効かないオプションは
README.md 末尾の既知乖離一覧（Known divergences）を参照。

**直接ファイルや HLS ストリームは落とせる？**
落とせる。直接の HTTP(S) ファイルと HLS VOD
（AES-128 含む）は、サイト用抽出器がなくてもネイティブに
ダウンロードする。ライブ HLS は未対応で、明示的な
エラーで失敗する。

**バッチ内の1件が失敗したら残りは？**
残りも実行される。各URLを順に処理し、失敗はURLごとに
報告され、1件でも失敗すれば終了コードは非ゼロになる。
プレイリストのエントリも同じ。

**ファイル名に `NA` が入るのはなぜ？**
出力テンプレートが、そのアイテムについてサイトが
提供していないフィールドを参照している（例:
uploader のないサイトで `%(uploader)s`）。`-o` から
そのフィールドを外すか、`-j` で利用可能なフィールドを
確認すること。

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

## 既知の乖離（params止まりのオプション）

以下のオプションはパースされてparamsに記録されるが、消費側が
未実装のため現時点では効果がない: --add-metadata、--add-chapters、
--embed-info-json、--split-chapters、--audio-quality、
--remux-video、--recode-video、--concat-playlist、
--parse-metadata、--load-info-json、
--exec-before-download、--js-runtimes、--remote-components、
--print-traffic、--legacy-server-connect、--ap-list-mso、
--dump-intermediate-pages、--load-pages、--rm-cache-dir、--use-id。
SponsorBlockのカテゴリ・区間フィルタ・API URL処理は純粋な
ヘルパーとして実装済みだが、区間の取得は未配線のため
--sponsorblock-mark、--sponsorblock-remove、--sponsorblock-api、
--no-sponsorblockもまだ効果がない。--no-check-certificatesは
互換のため記録のみで、証明書検証は意図的に無効化しない。
--extractor-descriptionsは抽出器キー一覧のみを表示し（説明文は
未移植）、--list-impersonate-targetsは対象なしと表示する。
--sleep-requestsのスロットルはHTTP session経由のfetch/get_bytes/
download_file/download_stream・リトライ・内部redirectに効き、
外部downloaderの起動間隔も空ける。外部ツール内部のリクエストと
更新確認には効かない。
--download-sectionsは全ファイル取得後にffmpeg stream copyで
区間を切る（本家は区間のみ取得）ため、切り口はキーフレームに
吸着し帯域は全量かかる。CLIダウンロード経路に.part再開はなく、
--continueは既存の宛先をスキップし、--no-continueは再取得する。
既存の「<宛先>.part」は明示警告のうえ最初から再取得し、.partは
残す。部分再開はライブラリ側ダウンローダ（continuedl）のみ。
retry/rate系（-R/--fragment-retries/--extractor-retries/
--retry-sleep/-r/--throttled-rate）の明示値はCLI直接DLと
外部downloaderにも接続済み（上限20、file-accessは100。
--file-access-retriesはライブラリ側のみ）。
