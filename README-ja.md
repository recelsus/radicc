# Radicc

## Description

- `rec`: 録音
- `fetch`: 録音せず番組情報だけ解決
- `list`: 局IDと日付で1日分の番組表を取得

- 番組ごとの `.conf` または URL から、Radikoタイムフリーの番組を録音してm4aを生成します。
- 画像(attached_pic)は可能な限り埋め込み(取得できない/不整合の場合は音声のみで継続)。

## Dependencies

- FFmpeg ライブラリ（libavformat, libavcodec, libavutil）と pkg-config
  - Arch: `sudo pacman -S ffmpeg`
  - Ubuntu/Debian: `sudo apt-get install -y libavformat-dev libavcodec-dev libavutil-dev pkg-config`
  - macOS: `brew install ffmpeg pkg-config`

FFmpeg は外部の実行時依存です。Radicc は FFmpeg を vendor 化、同梱、静的リンクしません。
配信用 package では、各 package manager の FFmpeg package に依存させます。

- Homebrew: `depends_on "ffmpeg"`
- Arch Linux/AUR: `depends=('ffmpeg')`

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

`service/record_service.h` の `radicc::execute_record_request(options)` が録音・情報解決の入口です。`radicc::CommandOptions` の `url` で単発録音を指定し、`fetch_only = true` で録音せず解決します。結果には保存先と番組情報が含まれます。アプリケーションエラーは `radicc::RadiccError` として通知されます。ライブラリには FFmpeg と実行時の `curl` が必要です。HTTP 処理とサーバーの配備は利用側のプロジェクトで行います。

## Environment Variables

Radiko のログイン情報と既定の保存先は、プロセスの環境変数で指定します。ログイン情報は任意です。

```bash
export RADIKO_USER=you@example.com
export RADIKO_PASS=yourpassword
export RADICC_DIR="$HOME/Radiko/"
```

`RADICC_DIR` は `-o` がない場合の既定保存先です。Radicc は `env` や `.env` ファイルを読みません。設定ディレクトリは番組ごとの `.conf` にのみ使用します。

ログイン成功後、ログイン応答または会員ログイン確認応答の `timefreeplus` を確認します。権限ありと確認できれば 30 日、それ以外は 7 日として判定します。プランの手動設定は不要です。期間外と判定できる場合は専用のエラーを表示します。番組個別の対象外指定など、期間以外の理由で取得できない場合もあります。7 日／30 日の違いは [radiko ヘルプ](https://help.radiko.jp/--67aeb822b872f9ca816d8519) を参照してください。

## Programme Config

`$XDG_CONFIG_HOME/radicc/`、`XDG_CONFIG_HOME` 未設定時は `~/.config/radicc/` に、番組ごとの `.conf` ファイルを置きます。`rec -t/-i` と `fetch -t/-i` はディレクトリ直下の `.conf` をすべて読みます。ファイル名は人間向けの目印で、検索には使いません。その他の拡張子は無視します。

```text
# ~/.config/radicc/anything.conf
name: Program Title
station: JORF
id: my-program
dir: Program Title
date_offset: 0
pfm:
img:
```

必須項目は `name` と `station` です。任意項目は `id`、`dir`、`date_offset`、`pfm`、`img` です。`dir` は保存先のサブディレクトリ、`date_offset` は 0 以上の整数で自動生成するファイル名の日付のみを補正します。空でない `pfm` と `img` は番組表から取得した値より優先します。`-t "Program Title"` で名前、`-i my-program` で ID を指定します。複数の設定が一致した場合はエラーです。空行と行頭 `#` のコメントを使用できます。値は引用符なし、または対応する一重・二重引用符で囲めます。不明なキーや重複したキーはエラーです。

検索では `name + station` を使い、週次番組表から終了済みの直近回を特定します。URL モードでは番組設定ファイルを読みません。

`rec` または `fetch` で `-t`／`-i` と `-1w`、`-2w`、`-3w`、`-4w` を組み合わせると、直近の終了済み放送を基準に 1～4 週間前の回を選べます。今日ではなく直近回から数えます。予定時刻の前後 1 日にある同名番組のうち、時刻が最も近い回を選びます。該当週が見つからない場合と、取得可能期間の範囲外の場合は区別してエラーにします。`--url` とは併用できません。

## Output Path Priority

保存先ディレクトリは `-o`、`RADICC_DIR`、実行ディレクトリ `./` の順です。番組設定に `dir` があれば、その下に保存します。ファイル名は通常 `<番組名>-YYYYMMDD.m4a` です。`-f` はファイル名を指定し、`.m4a` を省略すると自動で付けます。`-f` にパスは指定できず、指定した場合は `date_offset` によるファイル名の日付補正は適用されません。

## Usage

## Docker CLI

ホストに FFmpeg ライブラリを入れられない環境では、`docker/Dockerfile.cli` の CLI 用イメージを使えます。

GHCR のイメージを使う場合:

```bash
mkdir -p recordings
docker compose -f docker/docker-compose.cli.yml run --rm \
  radicc-cli rec --url 'https://radiko.jp/#!/ts/FMO/20250920140000'
```

認証情報は環境変数から渡せます。

```bash
RADIKO_USER=you@example.com RADIKO_PASS=yourpassword \
docker compose -f docker/docker-compose.cli.yml run --rm radicc-cli rec -i my-program
```

ローカルでビルドする場合:

```bash
docker build -f docker/Dockerfile.cli -t radicc-cli .
mkdir -p recordings
docker run --rm \
  --user "$(id -u):$(id -g)" \
  -e RADICC_DIR=/recordings \
  -v "$PWD/recordings:/recordings" \
  radicc-cli rec --url 'https://radiko.jp/#!/ts/FMO/20250920140000'
```

番組設定を使う場合は、`.conf` があるディレクトリをコンテナ内の `/home/app/.config/radicc` にマウントします。`docker/docker-compose.cli.yml` はリポジトリ直下の `config/` と `recordings/` をマウントします。認証情報は環境変数で渡します。

```bash
docker run --rm \
  --user "$(id -u):$(id -g)" \
  -e HOME=/home/app \
  -e XDG_CONFIG_HOME=/home/app/.config \
  -e RADICC_DIR=/recordings \
  -v "$PWD/config:/home/app/.config/radicc:ro" \
  -v "$PWD/recordings:/recordings" \
  radicc-cli rec -i my-program
```

### `rec`

通常

```bash
./radicc rec -i my-program # .conf に設定したもの
./radicc rec -i my-program -1w # 直近回の1週間前
./radicc rec --url 'https://radiko.jp/#!/ts/FMO/20250920140000' # URLから直接
./radicc rec --url 'https://radiko.jp/#!/ts/FMO/20250920140000' --date-offset 1 # URLから直接取得と日付補正
```

### `fetch`

録音せず、番組情報だけ解決します。

```bash
./radicc fetch -i my-program
./radicc fetch -t 'Program Title' -2w
./radicc fetch --url 'https://radiko.jp/#!/ts/FMO/20250920140000'
./radicc fetch --url 'https://radiko.jp/#!/ts/FMO/20250920140000' --json
```

### `list`

局IDと日付で1日分の番組表を取得します。

```bash
./radicc list --station-id JORF
./radicc list --station-id JORF --date 20260327
./radicc list --station-id JORF --date 20260327 --json
```

- `--date` 省略時は実行時の JST 当日
- 通常出力は整形リスト
- `--json` は `fzf` などに渡しやすい配列 JSON
- 各要素には `https://radiko.jp/#!/ts/{station_id}/{ft}` 形式のURLを作成しています

## Option

### `rec` / `fetch`

- `-t, --target <name>`: `.conf` の `name` で指定
- `-i, --id <id>`: `.conf` の `id` で指定
- `-u, --url <url>`: URLモード（番組設定ファイル非参照）
- `-o, --output <dir>`: 保存先ディレクトリ
- `-f, --filename <name>`: 出力ファイル名
- `--date-offset <days>`: ファイル名の日付を過去側へ補正
- `-1w` ～ `-4w`: 直近の終了済み放送から 1～4 週間前の回を指定
- `--json`: 解決結果を JSON 出力

### `list`

- `--station-id <id>`: 局ID
- `--date <YYYYMMDD>`: 対象日付
- `--json`: JSON 配列で出力

共通オプション: `-h, --help` と `-v, --version`。
