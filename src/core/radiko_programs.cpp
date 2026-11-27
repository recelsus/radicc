#include "core/radiko_programs.h"

#include "core/radiko_programs_xml.h"
#include "utils/date.h"
#include "utils/error.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <limits>

namespace radicc {
namespace {

constexpr std::int64_t kDaySeconds = 86400;

[[noreturn]] void fail_schedule_fetch(const std::string& station_id) {
  fail("Failed to fetch the Radiko programme schedule for station " + station_id + ".");
}

std::optional<ProgramEventInfo> find_by_ft(std::vector<ProgramEventInfo> programs, const std::string& ft) {
  for (auto& program : programs) {
    if (program.ft == ft) {
      fill_program_image_from_event_page(program);
      return std::move(program);
    }
  }
  return std::nullopt;
}

}  // namespace

bool is_valid_weeks_back(int weeks_back) {
  return weeks_back >= 1 && weeks_back <= kMaxWeeksBack;
}

std::int64_t weeks_before_unixtime(const std::string& latest_ft, int weeks_back) {
  if (!is_valid_datetime14(latest_ft) || !is_valid_weeks_back(weeks_back)) return -1;
  return to_unixtime_jst(latest_ft) - static_cast<std::int64_t>(weeks_back) * 7 * kDaySeconds;
}

std::optional<ProgramEventInfo> find_program_by_station_ft(
    const std::string& station_id,
    const std::string& ft) {
  if (station_id.empty() || !is_valid_datetime14(ft)) return std::nullopt;

  // Programmes after midnight belong to the previous broadcast day, so try both dates.
  const std::string ft_date = ft.substr(0, 8);
  bool fetch_failed = false;
  for (const auto& date : {ft_date, shift_date8(ft_date, -1)}) {
    auto daily = fetch_daily_programs(station_id, date);
    if (!daily) {
      fetch_failed = true;
      continue;
    }
    if (auto info = find_by_ft(std::move(*daily), ft)) return info;
  }
  auto weekly = fetch_weekly_programs(station_id);
  if (weekly) {
    if (auto info = find_by_ft(std::move(*weekly), ft)) return info;
  } else {
    fetch_failed = true;
  }
  if (fetch_failed) fail_schedule_fetch(station_id);
  return std::nullopt;
}

std::optional<ProgramEventInfo> find_nearest_weekly_program_info(
    const std::string& station_id,
    const std::string& title) {
  if (station_id.empty() || title.empty()) return std::nullopt;
  auto programs = fetch_weekly_programs(station_id);
  if (!programs) fail_schedule_fetch(station_id);
  const std::string now = from_unixtime_jst(std::time(nullptr));

  ProgramEventInfo* best = nullptr;
  for (auto& program : *programs) {
    if (program.title == title && program.to <= now && (!best || program.to > best->to)) {
      best = &program;
    }
  }
  if (!best) return std::nullopt;
  fill_program_image_from_event_page(*best);
  return *best;
}

std::optional<ProgramEventInfo> select_program_weeks_before(
    const std::vector<ProgramEventInfo>& programs,
    const std::string& title,
    const std::string& latest_ft,
    int weeks_back) {
  const std::int64_t expected_time = weeks_before_unixtime(latest_ft, weeks_back);
  if (title.empty() || expected_time < 0) return std::nullopt;
  const std::int64_t latest_time = to_unixtime_jst(latest_ft);

  const ProgramEventInfo* best = nullptr;
  std::int64_t best_distance = std::numeric_limits<std::int64_t>::max();
  for (const auto& program : programs) {
    if (program.title != title) continue;
    const std::int64_t start_time = to_unixtime_jst(program.ft);
    const std::int64_t end_time = to_unixtime_jst(program.to);
    if (start_time < 0 || end_time < 0) continue;
    const std::int64_t distance = std::llabs(start_time - expected_time);
    if (end_time <= start_time || end_time > latest_time || distance > kDaySeconds) continue;
    if (!best || distance < best_distance || (distance == best_distance && program.ft < best->ft)) {
      best = &program;
      best_distance = distance;
    }
  }
  if (!best) return std::nullopt;
  return *best;
}

std::optional<ProgramEventInfo> find_program_weeks_before(
    const std::string& station_id,
    const std::string& title,
    const std::string& latest_ft,
    int weeks_back) {
  const std::int64_t expected_time = weeks_before_unixtime(latest_ft, weeks_back);
  if (station_id.empty() || expected_time < 0) return std::nullopt;

  const std::string expected_date = from_unixtime_jst(expected_time).substr(0, 8);
  std::vector<ProgramEventInfo> programs;
  bool fetch_failed = false;
  for (const int day : {-1, 0, 1}) {
    auto daily = fetch_daily_programs(station_id, shift_date8(expected_date, day));
    if (!daily) {
      fetch_failed = true;
      continue;
    }
    programs.insert(programs.end(), daily->begin(), daily->end());
  }

  auto selected = select_program_weeks_before(programs, title, latest_ft, weeks_back);
  if (!selected && fetch_failed) fail_schedule_fetch(station_id);
  if (selected) fill_program_image_from_event_page(*selected);
  return selected;
}

std::vector<ProgramEventInfo> list_programs_by_station_date(
    const std::string& station_id,
    const std::string& yyyymmdd) {
  const std::string next_date = shift_date8(yyyymmdd, 1);
  if (station_id.empty() || next_date.empty()) return {};

  auto daily = fetch_daily_programs(station_id, yyyymmdd);
  if (daily && !daily->empty()) return std::move(*daily);

  std::cerr << "Warning: date schedule was " << (daily ? "empty" : "unavailable")
            << "; falling back to weekly schedule: "
            << station_id << " " << yyyymmdd << std::endl;
  // A broadcast day runs from 05:00 to 05:00 the next day.
  const std::string range_start = yyyymmdd + "050000";
  const std::string range_end = next_date + "050000";
  auto weekly = fetch_weekly_programs(station_id);
  if (!weekly) fail_schedule_fetch(station_id);
  auto programs = std::move(*weekly);
  programs.erase(
      std::remove_if(programs.begin(), programs.end(), [&](const ProgramEventInfo& program) {
        return program.ft < range_start || program.ft >= range_end;
      }),
      programs.end());
  if (programs.empty() && !daily) fail_schedule_fetch(station_id);
  return programs;
}

} // namespace radicc
