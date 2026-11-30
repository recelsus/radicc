# Radicc

## Description

- `rec`: 録音
- `fetch`: 録音せず番組情報だけ解決
- `list`: 設定済み番組と放送曜日・時刻を表示
- `schedule`: 局IDと日付で1日分の番組表を取得

- 番組ごとの `.conf` または URL から、Radikoタイムフリーの番組を録音してm4aを生成します。
- 画像(attached_pic)は可能な限り埋め込み(取得できない/不整合の場合は音声のみで継続)。

## Dependencies

- FFmpeg ライブラリ（libavformat, libavcodec, libavutil）、pkg-config、実行時の `curl`
  - Arch: `sudo pacman -S ffmpeg curl`
  - Ubuntu/Debian: `sudo apt-get install -y libavformat-dev libavcodec-dev libavutil-dev pkg-config curl`
  - macOS: `brew install ffmpeg pkg-config`

FFmpeg は外部の実行時依存です。Radicc は FFmpeg を vendor 化、同梱、静的リンクしません。
配信用 package では、各 package manager の FFmpeg package に依存させます。

- Homebrew: `depends_on "ffmpeg"`
- Arch Linux/AUR: `depends=('ffmpeg' 'curl')`

## Build

```bash
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j
```

ルートの `compile_commands.json` は、トップレベルの CMake ビルドディレクトリを参照します。

## Library Integration

別の CMake プロジェクトでは、`add_subdirectory` または `FetchContent` でこのリポジトリを取り込み、`radicc::core` にリンクできます。

```cmake
add_subdirectory(path/to/radicc)
target_link_libraries(your_server PRIVATE radicc::core)
```

公開ヘッダーは `include/radicc/` 以下のみです。

| ヘッダー | 内容 |
|---|---|
| `<radicc/record.h>` | `RecordRequest`、`RecordResult`、`record()`、`resolve()` |
| `<radicc/log.h>` | `LogLevel`、`LogCallback` |
| `<radicc/error.h>` | `RadiccError` |
| `<radicc/cancellation.h>` | `request_cancellation()`、`reset_cancellation()`、`remove_pending_recordings()` |

```cpp
#include <radicc/record.h>

radicc::RecordRequest request;
request.station_id = "JORF";            // または request.url = "https://radiko.jp/#!/ts/JORF/20260322003000"
request.ft = "20260322003000";
request.output_dir = "/srv/recordings";
// request.previous_broadcasts = 2;   // 任意: 同じタイトルの 2 回前の放送（1〜30）
request.credentials = radicc::RadikoCredentials{user, pass};  // 任意
request.log = [](radicc::LogLevel level, const std::string& message) { /* ... */ };

radicc::RecordResult result = radicc::record(request);  // または radicc::resolve(request)
```

- `record()` は録音し、`resolve()` は録音せずに同じメタデータと保存先を返します。失敗時はどちらも `radicc::RadiccError` を投げます。
- `resolve()` は公開されている番組表だけを読み、ログインしません（認証情報は使いません）。ログインしないとアカウントの範囲は分からないため、30 日はあくまで検索の上限です。`resolve()` が成功しても、そのアカウントで録音できるとは限りません。`record()` はログインして、アカウントの実際の範囲（7 日または 30 日）で確認します。
- 番組は必ず Radiko の番組表で確認し、終了時刻と既定のメタデータを取得します。リクエストの `title`、`artist`、`image_url` を指定すると、ファイル名とタグにはその値を使います。
- `previous_broadcasts = N`（1〜`radicc::kMaxPreviousBroadcasts`、つまり 30）を指定すると、同じ局・同じ番組表タイトルの N 回前の別放送回を探します。`station_id`／`ft` と `url` のどちらの指定でも使えます。タイトルが変わった回は自動では同一番組と判定できません。
- ライブラリは環境変数や `.conf` を読みません。保存先と認証情報はリクエストで渡します。認証情報は stdin 経由で `curl` に渡すため、プロセス一覧には出ません。
- ライブラリは FFmpeg のプロセス全体の設定を変更しません。FFmpeg 自身のメッセージは FFmpeg のロガー（既定では stderr）に出ます。抑えたい場合は、CLI と同じように利用側で `av_log_set_level(AV_LOG_ERROR)` を呼びます。
- 進行状況は `log` コールバックに（呼び出したスレッドで同期的に）渡されます。未設定なら stderr に出力します。
- 録音は保存先と同じディレクトリの一時ファイル `.radicc-*.m4a.part` に書き、完了後に正式な名前へ移動します。
- ライブラリはシグナルを処理しません。SIGINT/SIGTERM で終了するホストは、ハンドラから `radicc::request_cancellation()`（async-signal-safe）を呼べます。実行中の処理は一時ファイルを削除し、ログアウトしてから `RadiccError("Interrupted.")` を投げます。すぐに終了する場合は `radicc::remove_pending_recordings()` を呼びます。取り消しは現在プロセス全体に効きます。リクエスト単位の取り消しは、将来のバージョンで追加するかもしれません。

ライブラリには FFmpeg と実行時の `curl` が必要です。HTTP 処理とサーバーの配備は利用側のプロジェクトで行います。

## Environment Variables

CLI では、Radiko のログイン情報と既定の保存先をプロセスの環境変数で指定します。ログイン情報は任意です。ライブラリは環境変数を読みません。

```bash
export RADIKO_USER=you@example.com
export RADIKO_PASS=yourpassword
export RADICC_DIR="$HOME/Radiko/"
```

`RADICC_DIR` は `-o` がない場合の既定保存先です。Radicc は `env` や `.env` ファイルを読みません。設定ディレクトリは番組ごとの `.conf` にのみ使用します。

ログイン成功後、ログイン応答または会員ログイン確認応答の `timefreeplus` を確認します。権限ありと確認できれば 30 日、それ以外は 7 日として判定します。プランの手動設定は不要です。期間外と判定できる場合は専用のエラーを表示します。番組個別の対象外指定など、期間以外の理由で取得できない場合もあります。7 日／30 日の違いは [radiko ヘルプ](https://help.radiko.jp/--67aeb822b872f9ca816d8519) を参照してください。

## Programme Config

`$XDG_CONFIG_HOME/radicc/`、`XDG_CONFIG_HOME` 未設定時は `~/.config/radicc/` に、番組ごとの `.conf` ファイルを置きます。`rec -t/-i` と `fetch -t/-i` はディレクトリ直下の `.conf` をすべて読みます。ファイル名は人間向けの目印で、検索には使いません。その他の拡張子は無視します。

[`config/program.conf.example`](config/program.conf.example) をそのディレクトリへ `.conf` の名前でコピーし、番組名と放送局を Radiko の番組表に合わせて変更してください。`.example` 自体は読み込まれません。リポジトリ内の `config/` はサンプルやローカルファイル用で、CLI が読むのは上記の XDG ディレクトリです。

```text
# ~/.config/radicc/anything.conf
name: Program Title
station: JORF
id: my-program
dir: Program Title
date_offset: 0
# pfm: Presenter Name
# img: https://example.com/cover.jpg
```

必須項目は `name` と `station` です。任意項目は `id`、`dir`、`date_offset`、`pfm`、`img` です。`dir` が単一の名前なら保存先のサブディレクトリです。絶対パスまたは `~/` で始まる場合は、そのパスが保存先になります。ただし `-o` の指定が優先します。`date_offset` は 0 以上の整数で自動生成するファイル名の日付のみを補正します。空でない `pfm` と `img` は番組表から取得した値より優先します。`-t "Program Title"` で名前、`-i my-program` で ID を指定します。複数の設定が一致した場合はエラーです。空行と行頭 `#` のコメントを使用できます。値は引用符なし、または対応する一重・二重引用符で囲めます。不明なキーや重複したキーはエラーです。

検索では `name + station` を使い、週次番組表から終了済みの直近回を特定します。URL モードでは番組設定ファイルを読みません。

`rec`／`fetch` の `-N`（`-1`〜`-30`）は、同じ局・同じ番組表タイトルの N 回前の別放送回を指定します。設定の番組名・ID、`--url` のいずれでも使えます。設定番組では直近の終了済み放送、URL では指定した放送を起点に数えます。まず局の週次番組表を取得し、件数が足りない場合のみ取得可能期間内の古い日別番組表を調べます。番組表のリクエスト数を決めるのは N ではなく期間で、週次番組表の後は、期間内（最大 30 日分）の日別番組表を 1 日 1 回ずつ読みます。不定期の放送や臨時の放送も数えるため、日付を飛ばしません。取得できなかった日別番組表は、回数に影響しないと判断できる場合を除いてエラーにし、黙って飛ばすことはしません。録音時は、契約プランの 7 日または 30 日の範囲に収まらない回は録音できません。N 件見つからなかった場合は、検索した期間内に何件見つかったかを表示します。番組表のイベントIDは分割された同一回を区別するために使い、番組固定IDとしては扱いません。`-N` は録音対象を変更しますが、生成ファイル名だけに作用する `date_offset` には影響しません。

## Output Path Priority

保存先ディレクトリの優先順位は `-o`、番組設定の絶対パスまたは `~/` の `dir`、`RADICC_DIR`、実行ディレクトリ `./` の順です。相対指定の `dir` は選ばれた保存先の直下に付けます。ファイル名は通常 `<番組名>-YYYYMMDD.m4a` です。`-f` はファイル名を指定し、`.m4a` を省略すると自動で付けます。`-f` にパスは指定できず、指定した場合は `date_offset` によるファイル名の日付補正は適用されません。

## Recording and Cancellation

`rec` はログインや番組表の取得前に保存先のルートへ書き込めるか確認します。番組を特定した後、保存先のサブディレクトリも確認します。録音は保存先の隣に一時ファイルとして書き込み、完了時だけ正式名へ移動します。`fetch` は保存先を解決しますが、ディレクトリやファイルは作成しません。

Radiko は放送の終了から約 2 分後にタイムフリーで配信を始めます。それまでは、要求した時刻ではなくライブ配信のプレイリストを返します。Radicc は録音の前にこれを検出し（要求より長い音声が届くストリームも途中で止めます）、ライブの音声を録音せずにエラーにします。終了直後のこのエラーにはその旨が表示されるので、数分後に再度試してください。

CLI では最初の Ctrl-C で取り消しを要求し、通信や録音を止めて、一時ファイルの削除とログアウトを終えてから終了コード 130 で終了します。2 回目の Ctrl-C は即座に終了します。ライブラリ利用側は `<radicc/cancellation.h>` からプロセス全体の取り消しを要求できます。再び処理を始める前には `reset_cancellation()` を呼びます。

## Usage

### `rec`

通常

```bash
./radicc rec -i my-program # .conf に設定したもの
./radicc rec -i my-program -1 # 前回の放送
./radicc rec -i my-program -2 # 2回前の放送
./radicc rec --url 'https://radiko.jp/#!/ts/FMO/20250920140000' # URLから直接
./radicc rec --url 'https://radiko.jp/#!/ts/FMO/20250920140000' -1 # URLの前回分
./radicc rec --url 'https://radiko.jp/#!/ts/FMO/20250920140000' -2 # URLの2回前
./radicc rec --url 'https://radiko.jp/#!/ts/FMO/20250920140000' --date-offset 1 # URLから直接取得と日付補正
```

### `fetch`

録音せず、番組情報だけ解決します。公開されている番組表だけを読むため、Radiko にはログインしません。30 日は検索の上限で、そのアカウントでまだ録音できるか（7 日または 30 日）は `rec` で確認されます。JSON 出力の `recording_availability_checked` は `fetch` では `false`、成功した `rec` では `true` です。

```bash
./radicc fetch -i my-program
./radicc fetch -i my-program -2
./radicc fetch -t 'Program Title' -1
./radicc fetch --url 'https://radiko.jp/#!/ts/FMO/20250920140000'
./radicc fetch --url 'https://radiko.jp/#!/ts/FMO/20250920140000' -1
./radicc fetch --url 'https://radiko.jp/#!/ts/FMO/20250920140000' --json
```

### `list`

`$XDG_CONFIG_HOME/radicc/`（未設定時は `~/.config/radicc/`）の設定済み番組を、ID・局・放送曜日と時刻とともに表示します。曜日・時刻は Radiko の公開週次番組表から局ごとに1回取得します。ログインは不要です。現在の番組表にない番組は時刻欄を空欄にし、番組表を取得できなかった局には取得不可と表示します。同じ局と番組名を持つ複数の設定は、ID が異なっても同じ放送枠を表示します。

```bash
./radicc list
./radicc list --json
```

通常表示は設定ファイルごとに1行とし、Station・番組名・時間（JST）・ID の順に表示します。番組名列は最大48桁の表示幅とし、収まらない名前は末尾を `...` にします。週次番組表に該当がない場合は時間欄を空欄にします。`--json` は省略しない `name`、`id`、`station`、`schedule_available` と、JST の曜日・時刻を持つ `broadcasts` 配列を出力します。Radiko の放送日は05:00を境目とするため、日曜00:30は土曜24:30と表示します。

### `schedule`

局IDと日付で1日分の番組表を取得します。

```bash
./radicc schedule --station-id JORF
./radicc schedule --station-id JORF --date 20260327
./radicc schedule --station-id JORF --date 20260327 -7
./radicc schedule --station-id JORF --date 20260327 --json
```

- `--date` 省略時は実行時の JST 当日、前日、翌日の順に試します
- `-N`（1〜30）を指定すると、`--date` の指定日、未指定なら JST の当日を基準に N 日前を表示します
- 通常出力は整形リスト
- `--json` は `fzf` などに渡しやすい配列 JSON
- 各要素には `https://radiko.jp/#!/ts/{station_id}/{ft}` 形式のURLを作成しています

## Option

### `rec` / `fetch`

- `-t, --target <name>`: `.conf` の `name` で指定
- `-i, --id <id>`: `.conf` の `id` で指定
- `-u, --url <url>`: URLモード（番組設定ファイル非参照）
- `-N`（1〜30）: 同じタイトルの N 回前の放送回を指定
- `-t`、`-i`、`--url` のいずれか 1 つだけを指定します
- `-o, --output <dir>`: 保存先ディレクトリ
- `-f, --filename <name>`: 出力ファイル名
- `--date-offset <days>`: ファイル名の日付を過去側へ補正
- `--json`: 解決結果を JSON 出力

### `list`

- `--json`: 設定済み番組と放送枠を JSON 配列で出力

### `schedule`

- `--station-id <id>`: 局ID
- `--date <YYYYMMDD>`: 基準日
- `-N`（1〜30）: 基準日、未指定なら JST の当日から N 日前を指定
- `--json`: JSON 配列で出力

共通オプション: `-h, --help` と `-v, --version`。

## Bash Completion

Bash の起動設定から [`completions/radicc.bash`](completions/radicc.bash) を読み込むか、CMake で Bash 補完を読み込む場所にインストールしてください。サブコマンド、各コマンドのオプション、`-i`／`--id` の設定済み ID を補完します。ID は現在の番組 `.conf` をテキストとして読み、Radiko への通信や設定ファイルの実行は行いません。
