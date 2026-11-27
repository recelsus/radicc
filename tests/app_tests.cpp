#include "app/output_path.h"
#include "app/record_resolver.h"
#include "core/program_config.h"
#include "core/radiko_auth.h"
#include "core/radiko_programs.h"
#include "core/radiko_recorder.h"
#include "core/url_parser.h"
#include "utils/date.h"
#include "utils/error.h"
#include "utils/text.h"

#ifdef RADICC_TEST_CLI
#include "cli/arguments.h"
#endif

#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include <unistd.h>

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
      "",
      "宮本佳林の雑談ラジオ",
      "",
      ft,
      1);

  require(paths.filename == "宮本佳林の雑談ラジオ-20260710.m4a");

  const auto month_boundary = radicc::resolve_output_paths(
      "/recordings/", "", "", "Programme", "", "20260301003000", 1);
  require(month_boundary.filename == "Programme-20260228.m4a");
  require(month_boundary.directory_path == "/recordings/");
}

void test_separate_output_dir_and_filename() {
  const std::string ft = "20260711003000";
  const auto paths = radicc::resolve_output_paths(
      "/recordings/", "archive", "guest.m4a", "Programme", "Weekly", ft, 1);
  require(paths.output_path == "archive/Weekly/guest.m4a");
  require(paths.filename == "guest.m4a");

  const auto added_extension = radicc::resolve_output_paths(
      "/recordings/", "", "guest", "Programme", "", ft, 1);
  require(added_extension.output_path == "/recordings/guest.m4a");

  require(throws_radicc_error([&] {
    radicc::resolve_output_paths("./", "", "archive/guest.m4a", "Programme", "", ft, 0);
  }));
  require(throws_radicc_error([&] {
    radicc::resolve_output_paths("./", "", "guest.mp3", "Programme", "", ft, 0);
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

void test_failed_recording_preserves_output() {
  const auto output_dir = std::filesystem::temp_directory_path()
      / ("radicc-record-test-" + std::to_string(std::random_device{}()));
  std::filesystem::create_directory(output_dir);
  const auto output_path = output_dir / "existing.m4a";
  std::ofstream(output_path) << "original";

  radicc::RadikoStreamPlan plan;
  radicc::RadikoStreamSource source;
  source.chunks.push_back({(output_dir / "missing.aac").string(), 1});
  plan.sources.push_back(std::move(source));
  std::string message;
  try {
    radicc::record_radiko(plan, output_path.string(), {});
  } catch (const radicc::RadiccError& error) {
    message = error.what();
  }
  require(message.find("Failed to record the broadcast: avformat_open_input failed") != std::string::npos);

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
    try {
      radicc::record_radiko(plan, (locked_dir / "new.m4a").string(), {});
    } catch (const radicc::RadiccError& error) {
      prepare_message = error.what();
    }
    std::filesystem::permissions(locked_dir, std::filesystem::perms::owner_all);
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

void test_timefree_range() {
  const auto now = static_cast<std::time_t>(radicc::to_unixtime_jst("20261127000000"));
  require(radicc::is_week_offset_outside_timefree_range("20261122003000", 1, 7, now));
  require(!radicc::is_week_offset_outside_timefree_range("20261122003000", 3, 30, now));
  require(radicc::is_week_offset_outside_timefree_range("20261122003000", 4, 30, now));

  radicc::CommandOptions options;
  options.url = "https://radiko.jp/#!/ts/JORF/20200101000000";
  bool rejected_old_url = false;
  try {
    radicc::resolve_record_command(options, 7);
  } catch (const radicc::RadiccError& error) {
    rejected_old_url = std::string(error.what()).find("outside the available 7-day Radiko timefree range")
        != std::string::npos;
  }
  require(rejected_old_url);

  radicc::CommandOptions ambiguous;
  ambiguous.target = "Programme";
  ambiguous.id = "programme";
  require(throws_radicc_error([&] { radicc::resolve_record_command(ambiguous, 7); }));
  ambiguous.id.clear();
  ambiguous.url = "https://radiko.jp/#!/ts/JORF/20200101000000";
  require(throws_radicc_error([&] { radicc::resolve_record_command(ambiguous, 7); }));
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

#ifdef RADICC_TEST_CLI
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
  const auto list = parse("list", {"--station-id", "JORF", "--date", "20260322"});
  require(list.station_id == "JORF" && list.date == "20260322");

  require(throws_radicc_error([] { parse("rec", {"-i"}); }));
  require(throws_radicc_error([] { parse("rec", {"--date-offset", "-1"}); }));
  require(throws_radicc_error([] { parse("rec", {"--date-offset", "1x"}); }));
  require(throws_radicc_error([] { parse("rec", {"-1w", "-2w"}); }));
  require(throws_radicc_error([] { parse("rec", {"--station-id", "JORF"}); }));
  require(throws_radicc_error([] { parse("list", {"-t", "Programme"}); }));
  require(throws_radicc_error([] { parse("list", {"-1w"}); }));
  require(throws_radicc_error([] { parse("fetch", {"--bogus"}); }));
}
#endif

}  // namespace

int main() {
  test_date_arithmetic();
  test_timefree_url();
  test_decode_xml_entities();
  test_output_path_sanitizes_generated_names();
  test_output_path_keeps_apostrophe();
  test_output_path_date_offset();
  test_separate_output_dir_and_filename();
  test_output_directory_writable_check();
  test_failed_recording_preserves_output();
  test_program_configs();
  test_week_offset_selection();
  test_timefree_range();
  test_timefree_entitlement_parsing();
#ifdef RADICC_TEST_CLI
  test_arguments();
#endif
  return 0;
}
