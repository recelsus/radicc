#include "app/common.h"
#include "app/output_path.h"
#include "app/record_resolver.h"
#include "core/program_config.h"
#include "core/radiko_auth.h"
#include "core/radiko_programs.h"
#include "utils/date.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void require(bool condition) {
  if (!condition) throw std::runtime_error("test assertion failed");
}

void test_decode_xml_entities() {
  require(radicc::decode_xml_entities("モーニング娘。&apos;26") == "モーニング娘。'26");
  require(radicc::decode_xml_entities("&quot;A&amp;B&quot;") == "\"A&B\"");
  require(radicc::decode_xml_entities("&#39;&#x27;") == "''");
}

void test_output_path_sanitizes_generated_names() {
  const std::array<std::string, 3> datetime = {"2026", "0710", "210000"};
  const auto paths = radicc::resolve_output_paths(
      "/recordings/",
      "",
      "",
      "A/B:C*?\"<>|.",
      "Dir/Name:",
      datetime,
      0);

  require(paths.filename == "ABC-20260710.m4a");
  require(paths.dir_name == "DirName");
  require(paths.output_path == "/recordings/DirName/ABC-20260710.m4a");
}

void test_output_path_keeps_apostrophe() {
  const std::array<std::string, 3> datetime = {"2026", "0710", "210000"};
  const auto paths = radicc::resolve_output_paths(
      "/recordings/",
      "",
      "",
      "モーニング娘。'26井上春華のはるさんち",
      "井上春華のはるさんち",
      datetime,
      0);

  require(paths.filename == "モーニング娘。'26井上春華のはるさんち-20260710.m4a");
}

void test_output_path_date_offset() {
  const std::array<std::string, 3> datetime = {"2026", "0711", "003000"};
  const auto paths = radicc::resolve_output_paths(
      "/recordings/",
      "",
      "",
      "宮本佳林の雑談ラジオ",
      "",
      datetime,
      1);

  require(paths.filename == "宮本佳林の雑談ラジオ-20260710.m4a");
}

void test_separate_output_dir_and_filename() {
  const std::array<std::string, 3> datetime = {"2026", "0711", "003000"};
  const auto paths = radicc::resolve_output_paths(
      "/recordings/", "archive", "guest.m4a", "Programme", "Weekly", datetime, 1);
  require(paths.output_path == "archive/Weekly/guest.m4a");
  require(paths.filename == "guest.m4a");

  const auto added_extension = radicc::resolve_output_paths(
      "/recordings/", "", "guest", "Programme", "", datetime, 1);
  require(added_extension.output_path == "/recordings/guest.m4a");

  bool rejected_path = false;
  try {
    radicc::resolve_output_paths("./", "", "archive/guest.m4a", "Programme", "", datetime, 0);
  } catch (const radicc::RadiccError&) {
    rejected_path = true;
  }
  require(rejected_path);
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
  const auto login = radicc::parse_radiko_login_response(
      "{\"radiko_session\": \"test-session\", \"areafree\": true, \"timefreeplus\": true}");
  require(login && login->session_id == "test-session");
  require(login->is_areafree);
  require(login->has_timefree30 == true);
}

}  // namespace

int main() {
  test_decode_xml_entities();
  test_output_path_sanitizes_generated_names();
  test_output_path_keeps_apostrophe();
  test_output_path_date_offset();
  test_separate_output_dir_and_filename();
  test_program_configs();
  test_week_offset_selection();
  test_timefree_range();
  test_timefree_entitlement_parsing();
  return 0;
}
