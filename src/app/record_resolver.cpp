#include "app/record_resolver.h"

#include "app/common.h"
#include "core/radiko_programs.h"
#include "core/program_config.h"
#include "core/url_parser.h"
#include "utils/date.h"

#include <cstdint>
#include <ctime>
#include <tuple>

namespace radicc {
namespace {

[[noreturn]] void throw_timefree_range_error(int max_timefree_days) {
  print_error_and_exit("Broadcast is outside the available "
      + std::to_string(max_timefree_days) + "-day Radiko timefree range.");
}

void validate_program_age(const std::string& ft, int max_timefree_days) {
  const std::int64_t now = std::time(nullptr);
  const std::int64_t start_time = to_unixtime_jst(ft);
  if (start_time < 0) print_error_and_exit("Invalid broadcast datetime.");
  if (start_time > now) print_error_and_exit("Program points to a future broadcast.");
  if (now - start_time > static_cast<std::int64_t>(max_timefree_days) * 24 * 3600) {
    throw_timefree_range_error(max_timefree_days);
  }
}

void apply_url_mode(const CommandOptions& options, ResolvedRecord& resolved, int max_timefree_days) {
  auto parsed = parse_radiko_url(options.url);
  if (!parsed) print_error_and_exit("Invalid URL format.");

  std::array<std::string, 3> dt;
  std::tie(resolved.station_id, dt) = *parsed;
  const std::string ft = dt[0] + dt[1] + dt[2];
  validate_program_age(ft, max_timefree_days);

  auto info = find_program_by_station_ft(resolved.station_id, ft);
  if (!info) print_error_and_exit("Program not found by station+ft.");
  resolved.title = info->title;
  resolved.pfm = info->pfm;
  resolved.image_url = info->image_url;
  if (info->ft.size() == 14 && info->to.size() == 14) {
    resolved.datetime = {info->ft.substr(0, 4), info->ft.substr(4, 4), info->ft.substr(8)};
    resolved.duration = diff_minutes(info->ft, info->to);
  }
}

void apply_program_config(const CommandOptions& options, ResolvedRecord& resolved, int max_timefree_days) {
  if (options.target.empty() && options.id.empty()) {
    print_error_and_exit("Provide -t <name>, -i <id>, or --url.");
  }
  const auto programs = load_program_configs(get_program_config_directory());
  const auto config = select_program_config(programs, options.target, options.id);

  resolved.station_id = config.station;
  resolved.title = decode_xml_entities(config.name);
  resolved.dir_name = config.dir;
  resolved.pfm = config.pfm;
  resolved.image_url = config.img;
  if (!options.date_offset_set) resolved.date_offset = config.date_offset;

  auto latest = find_nearest_weekly_program_info(resolved.station_id, resolved.title);
  if (!latest) print_error_and_exit("Latest completed broadcast not found for the configured programme.");
  if (options.weeks_back > 0 && is_week_offset_outside_timefree_range(
          latest->ft, options.weeks_back, max_timefree_days, std::time(nullptr))) {
    throw_timefree_range_error(max_timefree_days);
  }
  auto info = options.weeks_back == 0 ? latest : find_program_weeks_before(
      resolved.station_id, resolved.title, latest->ft, options.weeks_back);
  if (!info) {
    print_error_and_exit("Broadcast not found " + std::to_string(options.weeks_back)
        + " week(s) before the latest completed broadcast.");
  }
  validate_program_age(info->ft, max_timefree_days);
  if (!info->image_url.empty()) resolved.image_url = info->image_url;
  if (!info->pfm.empty()) resolved.pfm = info->pfm;
  if (info->ft.size() == 14 && info->to.size() == 14) {
    resolved.datetime = {info->ft.substr(0, 4), info->ft.substr(4, 4), info->ft.substr(8)};
    resolved.duration = diff_minutes(info->ft, info->to);
  }
}

}  // namespace

bool is_week_offset_outside_timefree_range(
    const std::string& latest_ft,
    int weeks_back,
    int max_timefree_days,
    std::time_t now) {
  if (!is_valid_datetime14(latest_ft) || weeks_back < 1 || weeks_back > 4 || max_timefree_days <= 0) {
    return false;
  }
  const std::int64_t expected_time = to_unixtime_jst(latest_ft)
      - static_cast<std::int64_t>(weeks_back) * 7 * 86400;
  const std::int64_t newest_possible_time = expected_time + 86400;
  const std::int64_t cutoff = static_cast<std::int64_t>(now)
      - static_cast<std::int64_t>(max_timefree_days) * 86400;
  return newest_possible_time < cutoff;
}

ResolvedRecord resolve_record_command(const CommandOptions& options, int max_timefree_days) {
  if (options.weeks_back < 0 || options.weeks_back > 4 || (options.weeks_back != 0 && !options.url.empty())) {
    print_error_and_exit("Week offsets must be -1w through -4w with -t or -i.");
  }
  ResolvedRecord resolved;
  resolved.json_output = options.json_output;
  resolved.fetch_only = options.fetch_only;
  resolved.duration = options.duration;
  resolved.date_offset = options.date_offset;

  if (!options.url.empty()) {
    apply_url_mode(options, resolved, max_timefree_days);
  } else {
    apply_program_config(options, resolved, max_timefree_days);
  }

  if (options.duration > 0) resolved.duration = options.duration;

  if (!has_datetime_components(resolved.datetime)) {
    print_error_and_exit("Failed to resolve broadcast datetime. Check network connectivity or schedule data.");
  }
  if (resolved.duration <= 0) print_error_and_exit("Duration must be greater than 0.");
  if (resolved.station_id.empty()) print_error_and_exit("Station ID is required.");
  return resolved;
}

}  // namespace radicc
