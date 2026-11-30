# Radicc

A lightweight Radiko utility with four subcommands:

- `rec`: record a program to m4a
- `fetch`: resolve program information without recording
- `list`: list configured programmes and their weekly broadcast times
- `schedule`: list one day of schedule for a station

Recording uses FFmpeg libraries (`libavformat` / `libavcodec` / `libavutil`) for remuxing and metadata. Cover art is embedded when possible and falls back to audio-only when not.

## Dependencies

- FFmpeg libraries, pkg-config and the `curl` executable
  - Arch: `sudo pacman -S ffmpeg curl`
  - Ubuntu/Debian: `sudo apt-get install -y libavformat-dev libavcodec-dev libavutil-dev pkg-config curl`
  - macOS: `brew install ffmpeg pkg-config`

FFmpeg is an external runtime dependency. Radicc does not vendor, bundle, or statically link FFmpeg. Package manager builds should depend on the platform FFmpeg package instead:

- Homebrew: `depends_on "ffmpeg"`
- Arch Linux/AUR: `depends=('ffmpeg' 'curl')`

## Build

```bash
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j
```

The build fails if libav* are not found (CLI fallback is removed).

The root `compile_commands.json` points to the active top-level CMake build directory.

## Library Integration

The recording code is available to another CMake project as `radicc::core`. Add this repository with `add_subdirectory` or `FetchContent`, then link the target:

```cmake
add_subdirectory(path/to/radicc)
target_link_libraries(your_server PRIVATE radicc::core)
```

Only the headers under `include/radicc/` are public:

| Header | Contents |
|---|---|
| `<radicc/record.h>` | `RecordRequest`, `RecordResult`, `record()`, `resolve()` |
| `<radicc/log.h>` | `LogLevel`, `LogCallback` |
| `<radicc/error.h>` | `RadiccError` |
| `<radicc/cancellation.h>` | `request_cancellation()`, `reset_cancellation()`, `remove_pending_recordings()` |

```cpp
#include <radicc/record.h>

radicc::RecordRequest request;
request.station_id = "JORF";            // or request.url = "https://radiko.jp/#!/ts/JORF/20260322003000"
request.ft = "20260322003000";
request.output_dir = "/srv/recordings";
// request.previous_broadcasts = 2;   // optional: the 2nd earlier same-title broadcast (1-30)
request.credentials = radicc::RadikoCredentials{user, pass};  // optional
request.log = [](radicc::LogLevel level, const std::string& message) { /* ... */ };

radicc::RecordResult result = radicc::record(request);  // or radicc::resolve(request)
```

- `record()` records the broadcast; `resolve()` returns the same metadata and destination without recording. Both throw `radicc::RadiccError` on failure.
- `resolve()` reads only the public schedule and does not log in (credentials are ignored). Without a login the account's range is unknown, so 30 days is only a search limit: a successful `resolve()` does not mean the account can record the broadcast. `record()` logs in and enforces the account's actual 7- or 30-day range.
- The broadcast is always looked up in Radiko's programme schedule, which supplies the end time and default metadata. `title`, `artist` and `image_url` in the request override the schedule values for the file name and tags.
- `previous_broadcasts = N` (1 to `radicc::kMaxPreviousBroadcasts`, i.e. 30) finds the Nth preceding distinct broadcast with the same station and exact schedule title, for either `station_id`/`ft` or `url`. A changed title cannot be identified automatically.
- The library does not read environment variables or `.conf` files; pass the output directory and credentials in the request. Credentials reach `curl` through stdin and never appear in the process list.
- The library does not change FFmpeg's process-wide settings. FFmpeg writes its own messages through its logger (stderr by default); a host can quieten it with `av_log_set_level(AV_LOG_ERROR)`, as the CLI does.
- Progress messages go to the `log` callback (synchronously, on the calling thread), or to stderr when it is not set.
- Recordings are written to a temporary `.radicc-*.m4a.part` file beside the destination and moved into place when complete.
- Signals are not handled by the library. A host that shuts down on SIGINT/SIGTERM can call `radicc::request_cancellation()` from its handler (async-signal-safe): running calls stop, remove their temporary files, log out and throw `RadiccError("Interrupted.")`. To exit immediately instead, call `radicc::remove_pending_recordings()`. Cancellation currently applies to the whole process; per-request cancellation may be added in a future version.

The library requires FFmpeg and the `curl` executable at runtime. HTTP handling and server deployment belong in the consuming project.

## Environment Variables

The CLI takes optional Radiko credentials and the default output directory from process environment variables (the library does not read them):

```bash
export RADIKO_USER=you@example.com
export RADIKO_PASS=yourpassword
export RADICC_DIR="$HOME/Radiko/"
```

`RADICC_DIR` is the default output root when `-o` is absent. Radicc does not read `env` or `.env` files. The configuration directory is used only for programme `.conf` files.

After a successful login, Radicc checks the `timefreeplus` entitlement in the login response or the member login-check response. A confirmed entitlement selects 30 days; otherwise Radicc uses 7 days. No plan setting is needed. A broadcast outside that range produces a specific range error. An excluded programme may still fail for another reason. [Radiko's help](https://help.radiko.jp/--67aeb822b872f9ca816d8519) describes the 7-day and 30-day plans.

## Programme Config

Put one programme in each `.conf` file under `$XDG_CONFIG_HOME/radicc/`, or `~/.config/radicc/` when `XDG_CONFIG_HOME` is unset. All `.conf` files in that directory are read for `rec -t/-i` and `fetch -t/-i`. The filename is only a human label; lookup uses the `name` or `id` field. Other extensions are ignored.

Copy [`config/program.conf.example`](config/program.conf.example) into that directory with a `.conf` suffix, then replace the sample title and station with values from the Radiko schedule. The `.example` file itself is not loaded. The repository's `config/` directory is for examples and local files; the CLI reads the XDG directory above.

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

`name` and `station` are required. `id`, `dir`, `date_offset`, `pfm`, and `img` are optional. A single-name `dir` is a subdirectory of the output root. An absolute or `~/` `dir` is the complete destination unless `-o` is given; `-o` then takes precedence. `date_offset` is a non-negative integer that shifts only an automatically generated filename's date. Non-empty `pfm` and `img` values take precedence over programme data. Use `-t "Program Title"` to select by name or `-i my-program` to select by id. Duplicate matches are errors. Blank lines and full-line `#` comments are allowed. Values may be bare or enclosed in matching single or double quotes. Unknown or duplicate keys are errors.

The programme is discovered by `name + station` in the weekly schedule, using the nearest completed broadcast. URL mode does not read programme files.

Use `-N` (`-1` to `-30`) with `rec` or `fetch` to select the Nth previous distinct broadcast at the same station with the same schedule title. This works with a configured programme name or ID and with `--url`. For a configured programme, counting starts from its latest completed broadcast; for a URL, it starts from the specified broadcast. Radicc reads the station's weekly schedule first. If it cannot find enough broadcasts there, it checks older daily schedules within the available timefree range. Schedule requests are bounded by the range, not by N: after the weekly schedule, at most one daily schedule per day of the range (up to 30) is read, without skipping days, so that irregular or special broadcasts are counted. A daily schedule that cannot be fetched is an error unless it cannot affect the count; it is never skipped silently. The broadcast must still be within the account's 7- or 30-day range when recording. If N broadcasts are not found, the error states how many were found in the range searched. The event ID distinguishes split segments of one broadcast; it is not a stable programme ID. `-N` does not change `date_offset`, which affects only the generated filename.

## Output Path Priority

The output directory is resolved in this order:

1. `-o` directory
2. Absolute or `~/` `dir` in the selected programme's `.conf`
3. `RADICC_DIR`
4. current directory `./`

A relative `dir` is appended as one subdirectory; an absolute or `~/` `dir` names the complete destination. The default filename is `<programme name>-YYYYMMDD.m4a`. Use `-f` to provide a filename; `.m4a` is added when omitted. `-f` does not accept a path, and `date_offset` does not change an explicit filename. Parent directories are created automatically.

## Recording and Cancellation

Before `rec` logs in or fetches a schedule, it checks whether the output root can be written. After resolving the programme, it also checks the destination subdirectory. A recording is written to a temporary file beside the destination and moved into place only after completion. `fetch` resolves the destination without creating directories or files.

Radiko publishes a broadcast to timefree about two minutes after it ends. Until then it answers with a live playlist instead of the requested time; Radicc detects this before recording (and stops a stream that returns more audio than requested), so it fails instead of recording live audio. Such a failure soon after the end says so; try again a few minutes later.

In the CLI, the first Ctrl-C requests cancellation. Radicc stops the current network or recording operation, removes the temporary file and logs out before exiting with status 130. A second Ctrl-C terminates immediately. Library callers can request process-wide cancellation through `<radicc/cancellation.h>` and call `reset_cancellation()` before starting new work.

## Subcommands

### `rec`

Record a programme from a `.conf` file or a Radiko timeshift URL.

```bash
./radicc rec -i my-program
./radicc rec -i my-program -1
./radicc rec -i my-program -2
./radicc rec --url 'https://radiko.jp/#!/ts/FMO/20250920140000'
./radicc rec --url 'https://radiko.jp/#!/ts/FMO/20250920140000' -1
./radicc rec --url 'https://radiko.jp/#!/ts/FMO/20250920140000' -2
./radicc rec --url 'https://radiko.jp/#!/ts/FMO/20250920140000' --date-offset 1
```

### `fetch`

Resolve program info without recording. It reads only the public schedule and does not log in to Radiko. Its 30-day limit is a search limit; whether your account can still record the broadcast (7 or 30 days) is checked by `rec`. JSON output includes `recording_availability_checked: false` for `fetch` and `true` after a successful `rec`.

```bash
./radicc fetch -i my-program
./radicc fetch -i my-program -2
./radicc fetch -t 'Program Title' -1
./radicc fetch --url 'https://radiko.jp/#!/ts/FMO/20250920140000'
./radicc fetch --url 'https://radiko.jp/#!/ts/FMO/20250920140000' -1
./radicc fetch --url 'https://radiko.jp/#!/ts/FMO/20250920140000' --json
```

### `list`

List the programmes in `$XDG_CONFIG_HOME/radicc/` (or `~/.config/radicc/`) with their IDs, stations and weekly broadcast times. Times are read from Radiko's public weekly schedule with one request per station; no login is needed. A programme absent from the current schedule has a blank time cell; a station whose schedule cannot be fetched is labelled as unavailable. Configs with the same title and station show the same matching broadcast slots, even when their IDs differ.

```bash
./radicc list
./radicc list --json
```

Normal output has one row per config, with Station, Name, Time (JST) and ID columns. The name column uses up to 48 terminal cells; longer names end in `...`. A programme absent from the weekly schedule has a blank time cell. `--json` includes the full `name`, `id`, `station`, `schedule_available` and a `broadcasts` array of JST weekday and time pairs. The Radiko broadcast day starts at 05:00, so Sunday 00:30 is shown as Saturday 24:30.

### `schedule`

List one day of programs for a station.

```bash
./radicc schedule --station-id JORF
./radicc schedule --station-id JORF --date 20260327
./radicc schedule --station-id JORF --date 20260327 -7
./radicc schedule --station-id JORF --date 20260327 --json
```

- If `--date` is omitted, `radicc` tries the current JST date first, then the previous day, then the next day
- With `-N` (1–30), the date is shifted back by N days from `--date`, or from today's JST date when `--date` is absent
- Normal output prints a formatted list
- `--json` prints an array suitable for tools like `fzf`
- Each item includes a timefree URL in the form `https://radiko.jp/#!/ts/{station_id}/{ft}`

## Command Options

### `rec` / `fetch`

- `-t, --target <name>`: select by the `.conf` `name` field
- `-i, --id <id>`: select by the `.conf` `id` field
- `-u, --url <url>`: one-off URL mode
- `-N` (1–30): select the Nth previous same-title broadcast
- Choose exactly one of `-t`, `-i` and `--url`
- `-o, --output <dir>`: output directory
- `-f, --filename <name>`: output filename
- `--date-offset <days>`: shift the filename date backward
- `--json`: print resolved result as JSON

### `list`

- `--json`: print configured programmes and broadcast slots as JSON

### `schedule`

- `--station-id <id>`: station id
- `--date <YYYYMMDD>`: base date in JST
- `-N` (1–30): list N days before `--date` or today in JST
- `--json`: print raw JSON array

Global options: `-h, --help` and `-v, --version`.

## Bash Completion

Source [`completions/radicc.bash`](completions/radicc.bash) from your Bash startup file, or install the project with CMake into a prefix whose Bash completion directory is loaded. The completion offers subcommands, their options, and `-i` / `--id` values read from the current programme `.conf` files. It reads the files as text without contacting Radiko or running their contents.

## Notes

- Album is always the resolved title; artist is the configured `pfm` when set, or the fetched value otherwise.
- Library progress is sent to the request's log callback, or to stderr when no callback is set.
- Radicc is MIT licensed. FFmpeg remains an external dependency under its own licence terms.
- The HTTP server is intended to live in a separate repository that links `radicc::core`.
