#include "core/output_path.h"
#include "cli/record_resolver.h"
#include "cli/program_config.h"
#include "core/cancellation.h"
#include "core/radiko_auth.h"
#include "core/radiko_http.h"
#include "core/radiko_programs.h"
#include "core/radiko_programs_xml.h"
#include "core/radiko_recorder.h"
#include "core/url_parser.h"
#include "utils/date.h"
#include "utils/error.h"
#include "utils/text.h"

#include "cli/arguments.h"

#include <radicc/error.h>
#include <radicc/log.h>
#include <radicc/record.h>

#include <filesystem>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <functional>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <unistd.h>

extern "C" {
#include <libavutil/log.h>
}

namespace {

void require(bool condition) {
  if (!condition) throw std::runtime_error("test assertion failed");
}

bool throws_radicc_error(const std::function<void()>& action) {
  try {
    action();
  } catch (const radicc::RadiccError&) {
    return true;
  }
  return false;
}

void test_date_arithmetic() {
  // Pure JST arithmetic: independent of the process time zone and DST.
  require(radicc::minutes_between("20261025000000", "20261025050000") == 300);
  require(radicc::minutes_between("20260329003000", "20260329013000") == 60);
  require(radicc::minutes_between("20260101010000", "20260101000000") == 0);
  require(radicc::from_unixtime_jst(radicc::to_unixtime_jst("20240229235959")) == "20240229235959");
  require(radicc::shift_date8("20260301", -1) == "20260228");
  require(radicc::shift_date8("20261231", 1) == "20270101");
  require(radicc::is_valid_date8("20240229"));
  require(!radicc::is_valid_date8("20260230"));
  require(!radicc::is_valid_date8("2026013a"));
  require(radicc::time_hhmm("20260101053000") == "05:30");
}

void test_extract_http_status() {
  std::string ok = "<xml/>\nRADICC_HTTP_STATUS:200\n";
  require(radicc::extract_http_status(ok) == 200 && ok == "<xml/>");

  std::string not_found = "\nRADICC_HTTP_STATUS:404\n";
  require(radicc::extract_http_status(not_found) == 404 && not_found.empty());

  std::string no_response = "\nRADICC_HTTP_STATUS:000\n";
  require(radicc::extract_http_status(no_response) == 0 && no_response.empty());

  std::string without_newline = "body\nRADICC_HTTP_STATUS:301";
  require(radicc::extract_http_status(without_newline) == 301 && without_newline == "body");

  // A malformed marker still leaves only the body.
  std::string malformed = "body\nRADICC_HTTP_STATUS:2x0\n";
  require(radicc::extract_http_status(malformed) == 0 && malformed == "body");
  std::string trailing = "body\nRADICC_HTTP_STATUS:200\nextra";
  require(radicc::extract_http_status(trailing) == 0 && trailing == "body");

  std::string missing = "body without marker";
  require(radicc::extract_http_status(missing) == 0 && missing == "body without marker");

  // Only the last marker is ours.
  std::string repeated = "a\nRADICC_HTTP_STATUS:500\nb\nRADICC_HTTP_STATUS:200\n";
  require(radicc::extract_http_status(repeated) == 200 && repeated == "a\nRADICC_HTTP_STATUS:500\nb");
}

void test_curl_config_option() {
  require(radicc::curl_config_option("cookie", "radiko_session=abc") == "cookie = \"radiko_session=abc\"\n");
  require(radicc::curl_config_option("data-urlencode", "pass=a\"b\\c d&e")
      == "data-urlencode = \"pass=a\\\"b\\\\c d&e\"\n");
  require(radicc::curl_config_option("url", "x\ny\tz\r") == "url = \"x\\ny\\tz\\r\"\n");
}

void test_cancellation() {
  std::string output;
  // A running command is terminated and the caller sees RadiccError("Interrupted.").
  std::thread canceller([] {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    radicc::request_cancellation();
  });
  const auto started = std::chrono::steady_clock::now();
  std::string message;
  try {
    radicc::run_command_capture({"sleep", "5"}, output);
  } catch (const radicc::RadiccError& error) {
    message = error.what();
  }
  canceller.join();
  require(message == "Interrupted.");
  require(std::chrono::steady_clock::now() - started < std::chrono::seconds(3));

  // New cancellable commands are refused; clean-up commands still run.
  require(throws_radicc_error([&] { radicc::run_command_capture({"true"}, output); }));
  require(radicc::run_command_capture({"true"}, output, std::string(), false) == 0);

  radicc::reset_cancellation();
  require(!radicc::cancellation_requested());
  require(radicc::run_command_capture({"true"}, output) == 0);
}

void test_timefree_url() {
  const auto parsed = radicc::parse_radiko_url("https://radiko.jp/#!/ts/FMO/20250920140000");
  require(parsed && parsed->station_id == "FMO" && parsed->ft == "20250920140000");
  require(!radicc::parse_radiko_url("https://radiko.jp/#!/live/FMO"));
  require(radicc::build_timefree_url("FMO", "20250920140000") == "https://radiko.jp/#!/ts/FMO/20250920140000");
  require(radicc::build_timefree_url("", "20250920140000").empty());
}

void test_decode_xml_entities() {
  require(radicc::decode_xml_entities("モーニング娘。&apos;26") == "モーニング娘。'26");
  require(radicc::decode_xml_entities("&quot;A&amp;B&quot;") == "\"A&B\"");
  require(radicc::decode_xml_entities("&#39;&#x27;") == "''");
}

void test_output_path_sanitizes_generated_names() {
  const std::string ft = "20260710210000";
  const auto paths = radicc::resolve_output_paths(
      "/recordings/",
      "",
      "A/B:C*?\"<>|.",
      "Dir/Name:",
      ft,
      0);

  require(paths.filename == "ABC-20260710.m4a");
  require(paths.dir_name == "DirName");
  require(paths.output_path == "/recordings/DirName/ABC-20260710.m4a");
}

void test_output_path_keeps_apostrophe() {
  const std::string ft = "20260710210000";
  const auto paths = radicc::resolve_output_paths(
      "/recordings/",
      "",
      "モーニング娘。'26井上春華のはるさんち",
      "井上春華のはるさんち",
      ft,
      0);

  require(paths.filename == "モーニング娘。'26井上春華のはるさんち-20260710.m4a");
}

void test_output_path_date_offset() {
  const std::string ft = "20260711003000";
  const auto paths = radicc::resolve_output_paths(
      "/recordings/",
      "",
      "宮本佳林の雑談ラジオ",
      "",
      ft,
      1);

  require(paths.filename == "宮本佳林の雑談ラジオ-20260710.m4a");

  const auto month_boundary = radicc::resolve_output_paths(
      "/recordings/", "", "Programme", "", "20260301003000", 1);
  require(month_boundary.filename == "Programme-20260228.m4a");
  require(month_boundary.directory_path == "/recordings/");
}

void test_separate_output_dir_and_filename() {
  const std::string ft = "20260711003000";
  const auto paths = radicc::resolve_output_paths(
      "archive", "guest.m4a", "Programme", "Weekly", ft, 1);
  require(paths.output_path == "archive/Weekly/guest.m4a");
  require(paths.filename == "guest.m4a");

  const auto added_extension = radicc::resolve_output_paths(
      "/recordings/", "guest", "Programme", "", ft, 1);
  require(added_extension.output_path == "/recordings/guest.m4a");

  require(throws_radicc_error([&] {
    radicc::resolve_output_paths("./", "archive/guest.m4a", "Programme", "", ft, 0);
  }));
  require(throws_radicc_error([&] {
    radicc::resolve_output_paths("./", "guest.mp3", "Programme", "", ft, 0);
  }));
}

void test_configured_output_directory() {
  radicc::RecordRequest request;
  request.output_dir = "./";
  radicc::apply_configured_directory("Weekly", false, request);
  require(request.output_dir == "./" && request.subdirectory == "Weekly");

  const char* home = std::getenv("HOME");
  require(home && *home);
  radicc::apply_configured_directory("~/Music/Radio/Programme", false, request);
  require(request.output_dir == std::string(home) + "/Music/Radio/Programme");
  require(request.subdirectory.empty());

  request.output_dir = "/explicit/output";
  radicc::apply_configured_directory("~/Music/Radio/Programme", true, request);
  require(request.output_dir == "/explicit/output" && request.subdirectory.empty());
  require(throws_radicc_error([&] {
    radicc::apply_configured_directory("~Music/Radio", false, request);
  }));
  require(throws_radicc_error([&] {
    radicc::apply_configured_directory("Music/Radio", false, request);
  }));
}

void test_output_directory_writable_check() {
  const auto root = std::filesystem::temp_directory_path()
      / ("radicc-write-test-" + std::to_string(std::random_device{}()));
  std::filesystem::create_directory(root);

  radicc::ensure_output_directory_writable(root.string());
  // A missing subdirectory is checked through its nearest existing ancestor and not created.
  radicc::ensure_output_directory_writable((root / "new" / "nested").string() + "/");
  require(!std::filesystem::exists(root / "new"));
  require(std::filesystem::is_empty(root));

  std::ofstream(root / "file") << "x";
  require(throws_radicc_error([&] { radicc::ensure_output_directory_writable((root / "file").string()); }));
  require(throws_radicc_error([&] {
    radicc::ensure_output_directory_writable((root / "file" / "sub").string());
  }));

  if (geteuid() != 0) {
    const auto locked = root / "locked";
    std::filesystem::create_directory(locked);
    std::filesystem::permissions(locked, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
    const bool rejected = throws_radicc_error([&] { radicc::ensure_output_directory_writable(locked.string()); });
    const bool rejected_child = throws_radicc_error([&] {
      radicc::ensure_output_directory_writable((locked / "dir").string());
    });
    std::filesystem::permissions(locked, std::filesystem::perms::owner_all);
    require(rejected && rejected_child);
  }
  std::filesystem::remove_all(root);
}

// The playlists Radiko returned while probing a finished and a not-yet-available range.
void test_timefree_playlist_check() {
  const std::string finished =
      "#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-TARGETDURATION:5\n#EXT-X-MEDIA-SEQUENCE:31317723\n"
      "#EXT-X-PROGRAM-DATE-TIME:2026-11-29T04:00:00.034+09:00\n#EXTINF:5.035,\n"
      "https://example.com/segments/20261129_040000.aac\n#EXT-X-ENDLIST\n";
  const std::string live =
      "#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-TARGETDURATION:5\n#EXT-X-MEDIA-SEQUENCE:31318524\n"
      "#EXT-X-PROGRAM-DATE-TIME:2026-11-29T04:57:40.301+09:00\n#EXTINF:5.035,\n"
      "https://example.com/segments/20261129_045740.aac\n";
  std::string reason;
  require(radicc::is_timefree_media_playlist(finished));
  require(radicc::is_timefree_media_playlist(live));
  require(!radicc::is_timefree_media_playlist("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=64000\n"
      "https://example.com/media.m3u8\n"));
  require(radicc::is_complete_timefree_playlist(finished, "20261129040000", reason));
  require(!radicc::is_complete_timefree_playlist(live, "20261129060000", reason)
      && reason.find("live playlist") != std::string::npos);
  // Finished, but for another time than requested.
  require(!radicc::is_complete_timefree_playlist(finished, "20261129060000", reason)
      && reason.find("instead of 20261129060000") != std::string::npos);
  require(radicc::is_complete_timefree_playlist(finished, "20261129040010", reason));  // within tolerance
  require(!radicc::is_complete_timefree_playlist("<html></html>", "20261129040000", reason));
  require(!radicc::is_complete_timefree_playlist(
      "#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXTINF:5,\nhttps://example.com/a.aac\n#EXT-X-ENDLIST\n",
      "20261129040000", reason));
  require(reason.find("no programme date-time") != std::string::npos);
  require(!radicc::is_complete_timefree_playlist(
      "#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXT-X-PROGRAM-DATE-TIME:2026-11-29T04:00:00Z\n"
      "#EXTINF:5,\nhttps://example.com/a.aac\n#EXT-X-ENDLIST\n",
      "20261129040000", reason));
  require(reason.find("invalid programme date-time") != std::string::npos);
}

void test_failed_recording_preserves_output() {
  const auto output_dir = std::filesystem::temp_directory_path()
      / ("radicc-record-test-" + std::to_string(std::random_device{}()));
  std::filesystem::create_directory(output_dir);
  const auto output_path = output_dir / "existing.m4a";
  std::ofstream(output_path) << "original";

  radicc::RadikoStreamPlan plan;
  radicc::RadikoStreamSource source;
  radicc::RadikoStreamChunk missing;
  missing.url = (output_dir / "missing.aac").string();
  missing.duration_seconds = 1;
  source.chunks.push_back(missing);
  plan.sources.push_back(std::move(source));
  std::string message;
  bool stream_access_error = false;
  try {
    radicc::record_radiko(plan, output_path.string(), {});
  } catch (const radicc::StreamAccessError& error) {
    stream_access_error = true;
    message = error.what();
  } catch (const radicc::RadiccError& error) {
    message = error.what();
  }
  require(stream_access_error);
  require(message.find("Failed to record the broadcast: avformat_open_input failed") != std::string::npos);

  // An unrelated failure from another source must not be labelled as stream access.
  radicc::RadikoStreamPlan mixed_plan;
  mixed_plan.sources.emplace_back();
  mixed_plan.sources.push_back(plan.sources.front());
  bool mixed_stream_access_error = false;
  std::string mixed_message;
  try {
    radicc::record_radiko(mixed_plan, output_path.string(), {});
  } catch (const radicc::StreamAccessError& error) {
    mixed_stream_access_error = true;
    mixed_message = error.what();
  } catch (const radicc::RadiccError& error) {
    mixed_message = error.what();
  }
  require(!mixed_stream_access_error && mixed_message.find("Failed to record the broadcast") != std::string::npos);

  std::ifstream saved(output_path);
  std::string content;
  saved >> content;
  require(content == "original");
  std::size_t entry_count = 0;
  for (const auto& entry : std::filesystem::directory_iterator(output_dir)) {
    (void)entry;
    ++entry_count;
  }
  require(entry_count == 1);

  // A temporary file that cannot be created is reported like any other recording failure.
  if (geteuid() != 0) {
    const auto locked_dir = output_dir / "locked";
    std::filesystem::create_directory(locked_dir);
    std::filesystem::permissions(locked_dir, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
    std::string prepare_message;
    bool prepare_stream_access_error = false;
    try {
      radicc::record_radiko(plan, (locked_dir / "new.m4a").string(), {});
    } catch (const radicc::StreamAccessError& error) {
      prepare_stream_access_error = true;
      prepare_message = error.what();
    } catch (const radicc::RadiccError& error) {
      prepare_message = error.what();
    }
    std::filesystem::permissions(locked_dir, std::filesystem::perms::owner_all);
    require(!prepare_stream_access_error);
    require(prepare_message.find("Failed to prepare the recording: cannot create") != std::string::npos);
    require(std::filesystem::is_empty(locked_dir));
  }
  std::filesystem::remove_all(output_dir);
}

void test_program_configs() {
  const auto config_dir = std::filesystem::temp_directory_path()
      / ("radicc-config-test-" + std::to_string(std::random_device{}()));
  std::filesystem::create_directory(config_dir);
  {
    std::ofstream(config_dir / "test.conf")
        << "# The filename is not used for lookup.\n"
        << "name: Program One\nstation: JORF\nid: one\ndir: First\ndate_offset: 1\n";
    std::ofstream(config_dir / "another.conf")
        << "name: Program Two\nstation: FMO\nid: two\nimg: https://example.com/art.jpg\n";
    std::ofstream(config_dir / "old.toml") << "name = \"Ignored\"\n";
  }
  const auto programs = radicc::load_program_configs(config_dir);
  require(programs.size() == 2);
  require(radicc::select_program_config(programs, "Program One", "").id == "one");
  require(radicc::select_program_config(programs, "", "two").station == "FMO");
  require(radicc::select_program_config(programs, "Program One", "").date_offset == 1);
  {
    std::ofstream(config_dir / "duplicate.conf") << "name: Program One\nstation: TBS\nid: three\n";
  }
  const auto duplicated = radicc::load_program_configs(config_dir);
  bool rejected_duplicate = false;
  try {
    radicc::select_program_config(duplicated, "Program One", "");
  } catch (const radicc::RadiccError&) {
    rejected_duplicate = true;
  }
  require(rejected_duplicate);
  {
    std::ofstream(config_dir / "broken.conf") << "name: Broken\nstation: TBS\ndate_offset: -1\n";
  }
  bool rejected_invalid = false;
  try {
    radicc::load_program_configs(config_dir);
  } catch (const radicc::RadiccError&) {
    rejected_invalid = true;
  }
  require(rejected_invalid);
  std::filesystem::remove_all(config_dir);
}

void test_week_offset_selection() {
  std::vector<radicc::ProgramEventInfo> programs;
  auto add_program = [&](const std::string& title, const std::string& ft, const std::string& to) {
    radicc::ProgramEventInfo program;
    program.title = title;
    program.ft = ft;
    program.to = to;
    programs.push_back(program);
  };
  add_program("Weekly Show", "20261120180000", "20261120183000");
  add_program("Weekly Show", "20261113193000", "20261113200000");
  add_program("Another Show", "20261106180000", "20261106183000");
  add_program("Weekly Show", "20261030180000", "20261030183000");

  const auto one_week = radicc::select_program_weeks_before(
      programs, "Weekly Show", "20261127180000", 1);
  require(one_week && one_week->ft == "20261120180000");
  const auto two_weeks = radicc::select_program_weeks_before(
      programs, "Weekly Show", "20261127180000", 2);
  require(two_weeks && two_weeks->ft == "20261113193000");
  require(!radicc::select_program_weeks_before(programs, "Weekly Show", "20261127180000", 3));
  const auto four_weeks = radicc::select_program_weeks_before(
      programs, "Weekly Show", "20261127180000", 4);
  require(four_weeks && four_weeks->ft == "20261030180000");
  require(!radicc::select_program_weeks_before(programs, "Weekly Show", "20261127180000", 5));
  require(radicc::weeks_before_unixtime("20261127180000", 1)
      == radicc::to_unixtime_jst("20261120180000"));
  require(radicc::weeks_before_unixtime("20261127180000", 0) < 0);
  require(radicc::weeks_before_unixtime("invalid", 1) < 0);
}

void test_day_offset_selection() {
  std::vector<radicc::ProgramEventInfo> programs;
  auto add_program = [&](const std::string& title, const std::string& ft, const std::string& to) {
    radicc::ProgramEventInfo program;
    program.title = title;
    program.ft = ft;
    program.to = to;
    programs.push_back(program);
  };
  add_program("Daily Show", "20261128190000", "20261128200000");
  add_program("Daily Show", "20261127180000", "20261127190000");
  add_program("Daily Show", "20261126180000", "20261126190000");
  add_program("Another Show", "20261128180000", "20261128190000");

  const auto one_day = radicc::select_program_days_before(
      programs, "Daily Show", "20261129180000", 1);
  require(one_day && one_day->ft == "20261128190000");
  const auto two_days = radicc::select_program_days_before(
      programs, "Daily Show", "20261129180000", 2);
  require(two_days && two_days->ft == "20261127180000");
  require(!radicc::select_program_days_before(programs, "Daily Show", "20261129180000", 4));
  require(!radicc::select_program_days_before(programs, "Daily Show", "20261129180000", 0));
  radicc::ProgramEventInfo late_show;
  late_show.title = "Late Show";
  late_show.ft = "20261128003000";
  late_show.to = "20261128010000";
  const auto midnight = radicc::select_program_days_before({late_show}, "Late Show", "20261129003000", 1);
  require(midnight && midnight->ft == "20261128003000");
}

void test_previous_broadcast_selection() {
  const auto parsed = radicc::parse_programs_from_xml(
      "<radiko><prog id=\"broadcast-1\" ft=\"20261128190000\" to=\"20261128200000\">"
      "<title>Daily Show</title></prog></radiko>");
  require(parsed.size() == 1 && parsed.front().event_id == "broadcast-1");

  radicc::ProgramEventInfo original;
  original.event_id = "episode-3";
  original.title = "Daily Show";
  original.ft = "20261129190000";
  original.to = "20261129200000";

  std::vector<radicc::ProgramEventInfo> programs;
  auto add_program = [&](const std::string& event_id, const std::string& title,
                         const std::string& ft, const std::string& to) {
    radicc::ProgramEventInfo program;
    program.event_id = event_id;
    program.title = title;
    program.ft = ft;
    program.to = to;
    programs.push_back(program);
  };
  add_program("episode-1", "Daily Show", "20261127190000", "20261127200000");
  add_program("episode-2", "Daily Show", "20261128190000", "20261128200000");
  add_program("episode-2", "Daily Show", "20261128180000", "20261128190000");
  add_program("episode-3", "Daily Show", "20261129180000", "20261129190000");
  add_program("other", "Another Show", "20261129185000", "20261129190000");

  const auto previous = radicc::select_previous_program(programs, original, 1);
  require(previous && previous->event_id == "episode-2");
  const auto second_previous = radicc::select_previous_program(programs, original, 2);
  require(second_previous && second_previous->event_id == "episode-1");
  require(!radicc::select_previous_program(programs, original, 3));
  require(!radicc::select_previous_program(programs, original, 0));
  radicc::ProgramEventInfo oldest;
  oldest.event_id = "episode-1";
  oldest.title = "Daily Show";
  oldest.ft = "20261127190000";
  oldest.to = "20261127200000";
  require(!radicc::select_previous_program(programs, oldest, 1));
}

void test_timefree_range() {
  const auto now = static_cast<std::time_t>(radicc::to_unixtime_jst("20261127000000"));
  require(radicc::is_week_offset_outside_timefree_range("20261122003000", 1, 7, now));
  require(!radicc::is_week_offset_outside_timefree_range("20261122003000", 3, 30, now));
  require(radicc::is_week_offset_outside_timefree_range("20261122003000", 4, 30, now));

}

// The public API: requests are validated before any network access, and messages go to
// the request's log callback.
void test_record_request_validation() {
  std::vector<std::pair<radicc::LogLevel, std::string>> messages;
  radicc::RecordRequest request;
  request.url = "https://radiko.jp/#!/ts/JORF/20200101000000";
  request.output_dir = "unused";
  request.log = [&](radicc::LogLevel level, const std::string& message) { messages.emplace_back(level, message); };

  std::string message;
  try {
    radicc::resolve(request);
  } catch (const radicc::RadiccError& error) {
    message = error.what();
  }
  // resolve() does not log in and checks against the longest (30-day) range.
  require(message.find("outside the 30-day search limit of resolve (fetch)") != std::string::npos);
  require(!messages.empty() && messages.front().first == radicc::LogLevel::info);

  // A throwing callback does not change the outcome.
  request.log = [](radicc::LogLevel, const std::string&) { throw std::runtime_error("ignored"); };
  require(throws_radicc_error([&] { radicc::resolve(request); }));

  auto invalid = [](auto modify) {
    radicc::RecordRequest bad;
    bad.station_id = "JORF";
    bad.ft = "20200101000000";
    bad.output_dir = "unused";
    bad.log = [](radicc::LogLevel, const std::string&) {};
    modify(bad);
    std::string error_message;
    try {
      radicc::resolve(bad);
    } catch (const radicc::RadiccError& error) {
      error_message = error.what();
    }
    return error_message;
  };
  require(invalid([](radicc::RecordRequest& r) { r.output_dir.clear(); }).find("output_dir") != std::string::npos);
  require(invalid([](radicc::RecordRequest& r) { r.url = "https://radiko.jp/#!/ts/JORF/20200101000000"; })
      .find("either station_id and ft, or url") != std::string::npos);
  require(invalid([](radicc::RecordRequest& r) { r.station_id.clear(); r.ft.clear(); })
      .find("either station_id and ft, or url") != std::string::npos);
  require(invalid([](radicc::RecordRequest& r) { r.ft = "2020010100"; }).find("valid ft") != std::string::npos);
  require(invalid([](radicc::RecordRequest& r) { r.previous_broadcasts = -1; })
      .find("previous_broadcasts must be between 0 and 30") != std::string::npos);
  require(invalid([](radicc::RecordRequest& r) { r.previous_broadcasts = radicc::kMaxPreviousBroadcasts + 1; })
      .find("previous_broadcasts must be between 0 and 30") != std::string::npos);
  // previous_broadcasts works with station_id and ft as well as with url: the request
  // passes validation and stops only at the range check.
  require(invalid([](radicc::RecordRequest& r) { r.previous_broadcasts = 2; })
      .find("outside the 30-day search limit") != std::string::npos);
  require(invalid([](radicc::RecordRequest& r) { r.station_id.clear(); r.ft.clear(); r.url = "https://example.com/"; })
      .find("Invalid Radiko timeshift URL") != std::string::npos);
}

void test_cli_request_selection() {
  radicc::CommandOptions ambiguous;
  ambiguous.target = "Programme";
  ambiguous.id = "programme";
  require(throws_radicc_error([&] { radicc::build_record_request(ambiguous); }));
  ambiguous.id.clear();
  ambiguous.url = "https://radiko.jp/#!/ts/JORF/20200101000000";
  require(throws_radicc_error([&] { radicc::build_record_request(ambiguous); }));
  require(throws_radicc_error([&] { radicc::build_record_request(radicc::CommandOptions{}); }));

  radicc::CommandOptions url_mode;
  url_mode.url = "https://radiko.jp/#!/ts/JORF/20200101000000";
  url_mode.output = "out";
  url_mode.filename = "x";
  const auto request = radicc::build_record_request(url_mode);
  require(request.url == url_mode.url && request.output_dir == "out" && request.filename == "x");
  require(request.station_id.empty() && request.ft.empty());
  url_mode.days_back = 1;
  require(throws_radicc_error([&] { radicc::build_record_request(url_mode); }));
  url_mode.days_back = 0;
  url_mode.previous_broadcasts = 30;
  require(radicc::build_record_request(url_mode).previous_broadcasts == 30);
  url_mode.url.clear();
  url_mode.id = "daily";
  require(throws_radicc_error([&] { radicc::build_record_request(url_mode); }));
}

void test_timefree_entitlement_parsing() {
  require(radicc::parse_timefree30_entitlement("{\"timefreeplus\":true}") == true);
  require(radicc::parse_timefree30_entitlement("{\"timefreeplus\": false}") == false);
  require(radicc::parse_timefree30_entitlement("{\"timefreeplus\":\"1\"}") == true);
  require(!radicc::parse_timefree30_entitlement("{\"areafree\":true}").has_value());
  require(radicc::parse_timefree30_check_response("{\"status\":\"200\",\"timefreeplus\":true}") == true);
  require(radicc::parse_timefree30_check_response("{\"status\":200,\"timefreeplus\":false}") == false);
  require(!radicc::parse_timefree30_check_response("{\"status\":\"400\",\"timefreeplus\":true}")
      .has_value());
  require(!radicc::parse_timefree30_check_response("{\"status\":2000,\"timefreeplus\":true}")
      .has_value());
  const auto login = radicc::parse_radiko_login_response(
      "{\"radiko_session\": \"test-session\", \"areafree\": true, \"timefreeplus\": true}");
  require(login && login->session_id == "test-session");
  require(login->is_areafree);
  require(login->has_timefree30 == true);
}

radicc::CommandOptions parse(const std::string& command, std::vector<std::string> args) {
  args.insert(args.begin(), {"radicc", command});
  std::vector<char*> argv;
  for (auto& arg : args) argv.push_back(arg.data());
  radicc::CommandOptions options;
  radicc::parse_arguments("radicc", command, static_cast<int>(argv.size()), argv.data(), 2, options);
  return options;
}

void test_arguments() {
  const auto rec = parse("rec", {"-i", "one", "-2w", "--date-offset", "1", "--json"});
  require(rec.id == "one" && rec.weeks_back == 2 && rec.date_offset == 1 && rec.date_offset_set && rec.json_output);
  const auto rec_day = parse("rec", {"-i", "one", "-1d", "--date-offset", "2"});
  require(rec_day.days_back == 1 && rec_day.weeks_back == 0 && rec_day.date_offset == 2);
  const auto list = parse("list", {"--station-id", "JORF", "--date", "20260322"});
  require(list.station_id == "JORF" && list.date == "20260322");
  const auto list_relative = parse("list", {"--station-id", "JORF", "--date", "20260322", "-1w"});
  require(list_relative.date == "20260322" && list_relative.weeks_back == 1);
  require(radicc::shift_date8(list_relative.date, -list_relative.weeks_back * 7) == "20260315");

  require(throws_radicc_error([] { parse("rec", {"-i"}); }));
  require(throws_radicc_error([] { parse("rec", {"--date-offset", "-1"}); }));
  require(throws_radicc_error([] { parse("rec", {"--date-offset", "1x"}); }));
  require(throws_radicc_error([] { parse("rec", {"-1w", "-2w"}); }));
  require(throws_radicc_error([] { parse("rec", {"-1d", "-1w"}); }));
  require(throws_radicc_error([] { parse("rec", {"-1", "-1d"}); }));
  require(parse("fetch", {"--url", "https://radiko.jp/#!/ts/JORF/20261129190000", "-1"})
      .previous_broadcasts == 1);
  require(parse("fetch", {"--url", "https://radiko.jp/#!/ts/JORF/20261129190000", "-30"})
      .previous_broadcasts == 30);
  require(throws_radicc_error([] { parse("fetch", {"--url", "url", "-0"}); }));
  require(throws_radicc_error([] { parse("fetch", {"--url", "url", "-31"}); }));
  // Unknown options ending in d or w are not mistaken for relative offsets.
  for (const char* unknown : {"--bad", "--word", "-xd"}) {
    std::string unknown_message;
    try {
      parse("rec", {unknown});
    } catch (const radicc::RadiccError& error) {
      unknown_message = error.what();
    }
    require(unknown_message.find("Invalid argument") != std::string::npos);
  }
  require(throws_radicc_error([] { parse("fetch", {"--url", "url", "-2", "-3"}); }));
  require(throws_radicc_error([] { parse("list", {"-31d"}); }));
  require(throws_radicc_error([] { parse("list", {"-5w"}); }));
  require(throws_radicc_error([] { parse("rec", {"--station-id", "JORF"}); }));
  require(throws_radicc_error([] { parse("list", {"-t", "Programme"}); }));
  require(parse("list", {"--station-id", "JORF", "-1d"}).days_back == 1);
  require(throws_radicc_error([] { parse("fetch", {"--bogus"}); }));
}

}  // namespace

// Fake Radiko schedules for station TEST. Every schedule is empty unless set, and a
// listed failure makes that URL unreachable. Programmes carry an image so that no
// event page is requested.
class FakeSchedules {
 public:
  FakeSchedules() {
    radicc::set_schedule_fetcher_for_testing([this](const std::string& url) {
      radicc::ScheduleFetchResult result;
      if (failures_.count(url)) {
        result.status = radicc::ScheduleFetchStatus::unreachable;
        return result;
      }
      result.status = radicc::ScheduleFetchStatus::ok;
      const auto it = xml_.find(url);
      if (it != xml_.end()) result.programs = radicc::parse_programs_from_xml("<radiko>" + it->second + "</radiko>");
      return result;
    });
  }
  ~FakeSchedules() { radicc::set_schedule_fetcher_for_testing({}); }

  static std::string daily(const std::string& date) {
    return "https://radiko.jp/v3/program/station/date/" + date + "/TEST.xml";
  }
  static std::string weekly() { return "https://radiko.jp/v3/program/station/weekly/TEST.xml"; }

  void add(const std::string& url, const std::string& id, const std::string& title,
           const std::string& ft, const std::string& to) {
    xml_[url] += "<prog id=\"" + id + "\" ft=\"" + ft + "\" to=\"" + to + "\"><title>" + title
        + "</title><img>https://example.com/" + id + ".png</img></prog>";
  }
  void fail(const std::string& url) { failures_.insert(url); }

 private:
  std::map<std::string, std::string> xml_;
  std::set<std::string> failures_;
};

// Relative to one base date taken once, so that a run crossing midnight JST keeps all
// fake schedules consistent with each other.
std::string days_ago(int days) {
  static const std::string base = radicc::current_yyyymmdd_jst();
  return radicc::shift_date8(base, -days);
}

bool throws_containing(const std::function<void()>& action, const std::string& text) {
  try {
    action();
  } catch (const radicc::RadiccError& error) {
    return std::string(error.what()).find(text) != std::string::npos;
  }
  return false;
}

void test_merge_programs() {
  std::vector<radicc::ProgramEventInfo> programs(1);
  programs[0].event_id = "a";
  programs[0].ft = "20261127190000";
  programs[0].title = "Show";
  std::vector<radicc::ProgramEventInfo> incoming(2);
  incoming[0] = programs[0];
  incoming[0].image_url = "https://example.com/a.png";
  incoming[1] = programs[0];
  incoming[1].ft = "20261127193000";  // a second segment of the same event
  radicc::merge_programs(programs, incoming);
  require(programs.size() == 2);
  require(programs[0].image_url == "https://example.com/a.png");
}

// FIX A: a schedule that could not be fetched must not be skipped while counting.
void test_previous_search_with_missing_schedules() {
  const std::string d0 = days_ago(10), d1 = days_ago(11), d2 = days_ago(12);
  {
    // Original on d0 19:00 and an earlier one on d0 10:00; d1 is missing. -2 must not
    // jump to d2, because d1 could hold the real second-previous broadcast.
    FakeSchedules fake;
    fake.add(FakeSchedules::daily(d0), "ep3", "Show", d0 + "190000", d0 + "200000");
    fake.add(FakeSchedules::daily(d0), "ep2", "Show", d0 + "100000", d0 + "110000");
    fake.fail(FakeSchedules::daily(d1));
    fake.add(FakeSchedules::daily(d2), "ep1", "Show", d2 + "190000", d2 + "200000");
    require(throws_containing([&] {
      radicc::find_previous_program_by_station_ft("TEST", d0 + "190000", 2, 30);
    }, "Check network connectivity"));
    const auto first = radicc::find_previous_program_by_station_ft("TEST", d0 + "190000", 1, 30);
    require(first.status == radicc::PreviousSearchStatus::found && first.program->event_id == "ep2");
  }
  {
    // The original airs at 01:00, so it is in the previous day's schedule. The missing
    // schedule of its own date starts at 05:00, after the original, and can be ignored.
    FakeSchedules fake;
    fake.add(FakeSchedules::daily(d1), "late2", "Late", d0 + "010000", d0 + "020000");
    fake.add(FakeSchedules::daily(d1), "late1", "Late", d1 + "060000", d1 + "070000");
    fake.fail(FakeSchedules::daily(d0));
    const auto previous = radicc::find_previous_program_by_station_ft("TEST", d0 + "010000", 1, 30);
    require(previous.status == radicc::PreviousSearchStatus::found && previous.program->event_id == "late1");
  }
  {
    // A missing day during the walk back is an error as well.
    FakeSchedules fake;
    fake.add(FakeSchedules::daily(d0), "ep2", "Show", d0 + "190000", d0 + "200000");
    fake.fail(FakeSchedules::daily(days_ago(13)));
    require(throws_containing([&] {
      radicc::find_previous_program_by_station_ft("TEST", d0 + "190000", 1, 30);
    }, "Check network connectivity"));
  }
}

// FIX C: not enough broadcasts and out of range are reported separately.
void test_previous_search_outcomes() {
  const std::string d0 = days_ago(3);
  {
    FakeSchedules fake;
    fake.add(FakeSchedules::daily(d0), "ep2", "Show", d0 + "190000", d0 + "200000");
    fake.add(FakeSchedules::daily(days_ago(5)), "ep1", "Show", days_ago(5) + "190000", days_ago(5) + "200000");
    const auto result = radicc::find_previous_program_by_station_ft("TEST", d0 + "190000", 3, 30);
    require(result.status == radicc::PreviousSearchStatus::not_enough);
    require(result.found_count == 1 && result.searched_days == 30 && !result.program);
  }
  {
    // The weekly schedule already shows the previous broadcast, 8 days ago: out of a 7-day range.
    FakeSchedules fake;
    fake.add(FakeSchedules::weekly(), "ep2", "Show", d0 + "190000", d0 + "200000");
    fake.add(FakeSchedules::weekly(), "ep1", "Show", days_ago(8) + "190000", days_ago(8) + "200000");
    const auto result = radicc::find_previous_program_by_station_ft("TEST", d0 + "190000", 1, 7);
    require(result.status == radicc::PreviousSearchStatus::out_of_range && !result.program);
    const auto missing = radicc::find_previous_program_by_station_ft("TEST", d0 + "190000", 2, 7);
    require(missing.status == radicc::PreviousSearchStatus::not_enough && missing.found_count == 0);
  }
  {
    // F: the weekly schedule's oldest day is fetched again as a daily schedule; the
    // duplicate of the same broadcast is merged and counted once.
    FakeSchedules fake;
    const std::string old = days_ago(6);
    fake.add(FakeSchedules::weekly(), "ep3", "Show", d0 + "190000", d0 + "200000");
    fake.add(FakeSchedules::weekly(), "ep2", "Show", old + "190000", old + "200000");
    fake.add(FakeSchedules::daily(old), "ep2", "Show", old + "190000", old + "200000");
    fake.add(FakeSchedules::daily(days_ago(9)), "ep1", "Show", days_ago(9) + "190000", days_ago(9) + "200000");
    const auto result = radicc::find_previous_program_by_station_ft("TEST", d0 + "190000", 2, 30);
    require(result.status == radicc::PreviousSearchStatus::found && result.program->event_id == "ep1");
  }
}

// FIX A for -Nw and -Nd: the nearest candidate is not trusted when a schedule is missing.
void test_relative_search_with_missing_schedules() {
  const std::string latest = days_ago(1) + "190000";
  FakeSchedules fake;
  for (int day : {7, 9}) fake.add(FakeSchedules::daily(days_ago(day)), "d" + std::to_string(day), "Daily",
      days_ago(day) + "190000", days_ago(day) + "200000");
  fake.fail(FakeSchedules::daily(days_ago(8)));
  require(throws_radicc_error([&] { radicc::find_program_weeks_before("TEST", "Daily", latest, 1); }));

  fake.add(FakeSchedules::daily(days_ago(2)), "d2", "Daily", days_ago(2) + "190000", days_ago(2) + "200000");
  fake.fail(FakeSchedules::daily(days_ago(3)));
  require(throws_radicc_error([&] { radicc::find_program_days_before("TEST", "Daily", latest, 1); }));
}

// FIX B: a broadcast that is still on air is rejected.
void test_on_air_broadcast_is_rejected() {
  const std::int64_t now = std::time(nullptr);
  const std::string ft = radicc::from_unixtime_jst(now - 600);
  const std::string to = radicc::from_unixtime_jst(now + 1200);
  FakeSchedules fake;
  fake.add(FakeSchedules::daily(ft.substr(0, 8)), "live", "Live", ft, to);
  radicc::RecordRequest request;
  request.station_id = "TEST";
  request.ft = ft;
  request.output_dir = "unused";
  request.log = [](radicc::LogLevel, const std::string&) {};
  require(throws_containing([&] { radicc::resolve(request); }, "has not finished yet"));
}

int main() {
  av_log_set_level(AV_LOG_ERROR);  // keep libav quiet like the CLI
  test_date_arithmetic();
  test_timefree_url();
  test_extract_http_status();
  test_curl_config_option();
  test_cancellation();
  test_decode_xml_entities();
  test_output_path_sanitizes_generated_names();
  test_output_path_keeps_apostrophe();
  test_output_path_date_offset();
  test_separate_output_dir_and_filename();
  test_configured_output_directory();
  test_output_directory_writable_check();
  test_failed_recording_preserves_output();
  test_timefree_playlist_check();
  test_program_configs();
  test_week_offset_selection();
  test_day_offset_selection();
  test_previous_broadcast_selection();
  test_merge_programs();
  test_previous_search_with_missing_schedules();
  test_previous_search_outcomes();
  test_relative_search_with_missing_schedules();
  test_on_air_broadcast_is_rejected();
  test_timefree_range();
  test_record_request_validation();
  test_cli_request_selection();
  test_timefree_entitlement_parsing();
  test_arguments();
  return 0;
}
