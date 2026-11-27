#include "app/record_resolver.h"

#include "core/program_config.h"
#include "core/radiko_programs.h"
#include "core/url_parser.h"
#include "utils/date.h"
#include "utils/error.h"
#include "utils/text.h"

#include <cstdint>

namespace radicc {
namespace {

constexpr std::int64_t kDaySeconds = 86400;

[[noreturn]] void throw_timefree_range_error(int max_timefree_days) {
  fail("Broadcast is outside the available "
      + std::to_string(max_timefree_days) + "-day Radiko timefree range.");
}

void validate_program_age(const std::string& ft, int max_timefree_days) {
  const std::int64_t now = std::time(nullptr);
  const std::int64_t start_time = to_unixtime_jst(ft);
  if (start_time < 0) fail("Invalid broadcast datetime.");
  if (start_time > now) fail("Program points to a future broadcast.");
  if (now - start_time > static_cast<std::int64_t>(max_timefree_days) * kDaySeconds) {
    throw_timefree_range_error(max_timefree_days);
  }
}

void set_broadcast(ResolvedRecord& resolved, const ProgramEventInfo& info) {
  resolved.ft = info.ft;
  resolved.to = info.to;
  resolved.duration = minutes_between(info.ft, info.to);
}

void apply_url_mode(const CommandOptions& options, ResolvedRecord& resolved, int max_timefree_days) {
  const auto parsed = parse_radiko_url(options.url);
  if (!parsed) fail("Invalid URL format.");
  resolved.station_id = parsed->station_id;
  validate_program_age(parsed->ft, max_timefree_days);

  const auto info = find_program_by_station_ft(resolved.station_id, parsed->ft);
  if (!info) fail("Program not found by station+ft.");
  resolved.title = info->title;
  resolved.pfm = info->pfm;
  resolved.image_url = info->image_url;
  set_broadcast(resolved, *info);
}

void apply_program_config(const CommandOptions& options, ResolvedRecord& resolved, int max_timefree_days) {
  if (options.target.empty() && options.id.empty()) {
    fail("Provide -t <name>, -i <id>, or --url.");
  }
  const auto programs = load_program_configs(get_program_config_directory());
  const auto config = select_program_config(programs, options.target, options.id);

  resolved.station_id = config.station;
  resolved.title = decode_xml_entities(config.name);
  resolved.dir_name = config.dir;
  if (!options.date_offset_set) resolved.date_offset = config.date_offset;

  const auto latest = find_nearest_weekly_program_info(resolved.station_id, resolved.title);
  if (!latest) fail("Latest completed broadcast not found for the configured programme.");
  if (options.weeks_back > 0 && is_week_offset_outside_timefree_range(
          latest->ft, options.weeks_back, max_timefree_days, std::time(nullptr))) {
    throw_timefree_range_error(max_timefree_days);
  }
  const auto info = options.weeks_back == 0 ? latest : find_program_weeks_before(
      resolved.station_id, resolved.title, latest->ft, options.weeks_back);
  if (!info) {
    fail("Broadcast not found " + std::to_string(options.weeks_back)
        + " week(s) before the latest completed broadcast.");
  }
  validate_program_age(info->ft, max_timefree_days);
  resolved.image_url = config.img.empty() ? info->image_url : config.img;
  resolved.pfm = config.pfm.empty() ? info->pfm : config.pfm;
  set_broadcast(resolved, *info);
}

}  // namespace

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

ResolvedRecord resolve_record_command(const CommandOptions& options, int max_timefree_days) {
  const int selectors = !options.target.empty() + !options.id.empty() + !options.url.empty();
  if (selectors > 1) fail("Use only one of -t <name>, -i <id>, or --url.");
  if (options.weeks_back != 0 && (!is_valid_weeks_back(options.weeks_back) || !options.url.empty())) {
    fail("Week offsets must be -1w through -4w with -t or -i.");
  }
  ResolvedRecord resolved;
  resolved.date_offset = options.date_offset;

  if (!options.url.empty()) {
    apply_url_mode(options, resolved, max_timefree_days);
  } else {
    apply_program_config(options, resolved, max_timefree_days);
  }

  if (!is_valid_datetime14(resolved.ft) || !is_valid_datetime14(resolved.to)) {
    fail("Failed to resolve broadcast datetime. Check network connectivity or schedule data.");
  }
  if (resolved.duration <= 0) fail("Duration must be greater than 0.");
  if (resolved.station_id.empty()) fail("Station ID is required.");
  return resolved;
}

}  // namespace radicc
