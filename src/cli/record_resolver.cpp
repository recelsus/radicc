#include "cli/record_resolver.h"

#include "cli/environment.h"
#include "cli/program_config.h"
#include "core/output_path.h"
#include "core/radiko_programs.h"
#include "core/timefree.h"
#include "utils/date.h"
#include "utils/error.h"
#include "utils/text.h"

#include <cstdint>
#include <cstdlib>
#include <filesystem>

namespace radicc {
namespace {

constexpr std::int64_t kDaySeconds = 86400;
// The account's actual range (7 or 30 days) is known only after login inside the
// library, which enforces it. Here only offsets beyond kLongestTimefreeDays are rejected.

void validate_selection(const CommandOptions& options) {
  const int selectors = !options.target.empty() + !options.id.empty() + !options.url.empty();
  if (selectors > 1) fail("Use only one of -t <name>, -i <id>, or --url.");
  if (selectors == 0) fail("Provide -t <name>, -i <id>, or --url.");
  if (options.previous_broadcasts < 0 || (options.previous_broadcasts > 0 && options.url.empty())) {
    fail("-N requires --url and a positive count.");
  }
  if ((options.weeks_back != 0 || options.days_back != 0) && !options.url.empty()) {
    fail("Relative offsets require -t or -i, not --url.");
  }
  if (options.weeks_back != 0 && !is_valid_weeks_back(options.weeks_back)) {
    fail("Week offsets must be -1w through -4w.");
  }
  if (options.days_back < 0 || options.days_back > kMaxDaysBack
      || (options.days_back != 0 && options.weeks_back != 0)) {
    fail("Day offsets must be -1d through -30d, and only one offset may be used.");
  }
}

// Fills station_id, ft and the configured metadata for -t/-i.
void apply_program_config(const CommandOptions& options, RecordRequest& request) {
  const auto programs = load_program_configs(get_program_config_directory());
  const auto config = select_program_config(programs, options.target, options.id);
  const std::string title = decode_xml_entities(config.name);

  apply_configured_directory(config.dir, !options.output.empty(), request);
  if (!options.fetch_only) ensure_output_directory_writable(request.output_dir);

  const auto latest = find_nearest_weekly_program_info(config.station, title);
  if (!latest) fail("Latest completed broadcast not found for the configured programme.");
  if (options.weeks_back > 0 && is_week_offset_outside_timefree_range(
          latest->ft, options.weeks_back, kLongestTimefreeDays, std::time(nullptr))) {
    fail("Broadcast is outside the available " + std::to_string(kLongestTimefreeDays)
        + "-day Radiko timefree range.");
  }
  if (options.days_back > 0) {
    const std::string target_date = shift_date8(latest->ft.substr(0, 8), -options.days_back);
    const std::int64_t newest_possible_time = to_unixtime_jst(target_date + "235959");
    const std::int64_t cutoff = static_cast<std::int64_t>(std::time(nullptr))
        - static_cast<std::int64_t>(kLongestTimefreeDays) * kDaySeconds;
    if (newest_possible_time >= 0 && newest_possible_time < cutoff) {
      fail("Broadcast is outside the available " + std::to_string(kLongestTimefreeDays)
          + "-day Radiko timefree range.");
    }
  }
  const auto info = options.weeks_back > 0
      ? find_program_weeks_before(config.station, title, latest->ft, options.weeks_back)
      : options.days_back > 0
          ? find_program_days_before(config.station, title, latest->ft, options.days_back)
          : latest;
  if (!info) {
    const std::string offset = options.weeks_back > 0
        ? std::to_string(options.weeks_back) + " week(s)"
        : std::to_string(options.days_back) + " day(s)";
    fail("Broadcast not found " + offset + " before the latest completed broadcast.");
  }

  request.station_id = config.station;
  request.ft = info->ft;
  request.title = title;
  request.artist = config.pfm;
  request.image_url = config.img;
  if (!options.date_offset_set) request.date_offset = config.date_offset;
}

}  // namespace

void apply_configured_directory(
    const std::string& configured_dir,
    bool output_override,
    RecordRequest& request) {
  if (configured_dir.empty()) return;
  std::string directory = configured_dir;
  if (directory.front() == '~') {
    if (directory.size() > 1 && directory[1] != '/') {
      fail("Programme dir supports only ~/ for home-relative paths.");
    }
    if (output_override) {
      request.subdirectory.clear();
      return;
    }
    const char* home = std::getenv("HOME");
    if (!home || !*home) fail("HOME is required for a programme dir beginning with ~.");
    directory = std::string(home) + directory.substr(1);
  }
  if (std::filesystem::path(directory).is_absolute()) {
    if (!output_override) request.output_dir = directory;
    request.subdirectory.clear();
    return;
  }
  if (directory.find('/') != std::string::npos || directory.find('\\') != std::string::npos) {
    fail("Relative programme dir must be one directory name; use an absolute or ~/ path for a full destination.");
  }
  request.subdirectory = directory;
}

std::string programme_selector(const CommandOptions& options) {
  return options.id.empty() ? options.target : options.id;
}

bool is_week_offset_outside_timefree_range(
    const std::string& latest_ft,
    int weeks_back,
    int max_timefree_days,
    std::time_t now) {
  const std::int64_t expected_time = weeks_before_unixtime(latest_ft, weeks_back);
  if (expected_time < 0 || max_timefree_days <= 0) return false;
  // The selected episode may start up to one day after the expected time.
  const std::int64_t newest_possible_time = expected_time + kDaySeconds;
  const std::int64_t cutoff = static_cast<std::int64_t>(now)
      - static_cast<std::int64_t>(max_timefree_days) * kDaySeconds;
  return newest_possible_time < cutoff;
}

RecordRequest build_record_request(const CommandOptions& options) {
  validate_selection(options);

  RecordRequest request;
  request.output_dir = options.output.empty() ? default_output_directory() : options.output;
  request.filename = options.filename;
  request.date_offset = options.date_offset;
  // Only recording logs in; resolve() (fetch) reads the public schedule.
  if (!options.fetch_only) request.credentials = read_radiko_credentials();

  if (!options.url.empty()) {
    request.url = options.url;
    request.previous_broadcasts = options.previous_broadcasts;
    return request;
  }
  apply_program_config(options, request);
  return request;
}

}  // namespace radicc
