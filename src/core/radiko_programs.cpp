#include "core/radiko_programs.h"

#include "core/radiko_programs_xml.h"
#include "utils/date.h"
#include "utils/error.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <limits>
#include <utility>

namespace radicc {
namespace {

constexpr std::int64_t kDaySeconds = 86400;

// Collects schedule fetch failures so that a lookup which finds nothing can report why.
// A network failure takes precedence over an HTTP error or rejection.
class ScheduleFailures {
 public:
  explicit ScheduleFailures(std::string station_id) : station_id_(std::move(station_id)) {}

  // Records a failed fetch and returns whether the result can be used.
  bool accept(const ScheduleFetchResult& result) {
    if (result.status == ScheduleFetchStatus::unreachable) unreachable_ = true;
    if (result.status == ScheduleFetchStatus::http_error) http_error_ = true;
    if (result.status == ScheduleFetchStatus::rejected) rejected_ = true;
    if (result.status == ScheduleFetchStatus::invalid) invalid_ = true;
    return result.ok();
  }

  bool any() const { return unreachable_ || http_error_ || rejected_ || invalid_; }

  void throw_if_any() const {
    if (unreachable_) {
      fail("Failed to fetch the Radiko programme schedule for station " + station_id_
          + ". Check network connectivity.");
    }
    if (http_error_) {
      fail("Radiko returned an HTTP error while fetching the programme schedule for station "
          + station_id_ + ". Try again later.");
    }
    if (rejected_) {
      fail("Radiko rejected the programme schedule request for station " + station_id_
          + ". Check the station ID and date.");
    }
    if (invalid_) fail("Invalid station ID or date for the Radiko programme schedule: " + station_id_);
  }

 private:
  std::string station_id_;
  bool unreachable_ = false;
  bool http_error_ = false;
  bool rejected_ = false;
  bool invalid_ = false;
};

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
  ScheduleFailures failures(station_id);
  for (const auto& date : {ft_date, shift_date8(ft_date, -1)}) {
    auto daily = fetch_daily_programs(station_id, date);
    if (!failures.accept(daily)) continue;
    if (auto info = find_by_ft(std::move(daily.programs), ft)) return info;
  }
  auto weekly = fetch_weekly_programs(station_id);
  if (failures.accept(weekly)) {
    if (auto info = find_by_ft(std::move(weekly.programs), ft)) return info;
  }
  failures.throw_if_any();
  return std::nullopt;
}

std::optional<ProgramEventInfo> find_nearest_weekly_program_info(
    const std::string& station_id,
    const std::string& title) {
  if (station_id.empty() || title.empty()) return std::nullopt;
  auto weekly = fetch_weekly_programs(station_id);
  ScheduleFailures failures(station_id);
  if (!failures.accept(weekly)) failures.throw_if_any();
  const std::string now = from_unixtime_jst(std::time(nullptr));

  ProgramEventInfo* best = nullptr;
  for (auto& program : weekly.programs) {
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
  ScheduleFailures failures(station_id);
  for (const int day : {-1, 0, 1}) {
    auto daily = fetch_daily_programs(station_id, shift_date8(expected_date, day));
    if (!failures.accept(daily)) continue;
    programs.insert(programs.end(), daily.programs.begin(), daily.programs.end());
  }

  auto selected = select_program_weeks_before(programs, title, latest_ft, weeks_back);
  if (!selected) failures.throw_if_any();
  if (selected) fill_program_image_from_event_page(*selected);
  return selected;
}

std::vector<ProgramEventInfo> list_programs_by_station_date(
    const std::string& station_id,
    const std::string& yyyymmdd) {
  const std::string next_date = shift_date8(yyyymmdd, 1);
  if (station_id.empty() || next_date.empty()) return {};

  ScheduleFailures failures(station_id);
  auto daily = fetch_daily_programs(station_id, yyyymmdd);
  if (failures.accept(daily) && !daily.programs.empty()) return std::move(daily.programs);

  std::cerr << "Warning: date schedule was " << (daily.ok() ? "empty" : "unavailable")
            << "; falling back to weekly schedule: "
            << station_id << " " << yyyymmdd << std::endl;
  // A broadcast day runs from 05:00 to 05:00 the next day.
  const std::string range_start = yyyymmdd + "050000";
  const std::string range_end = next_date + "050000";
  auto weekly = fetch_weekly_programs(station_id);
  if (!failures.accept(weekly)) failures.throw_if_any();
  auto programs = std::move(weekly.programs);
  programs.erase(
      std::remove_if(programs.begin(), programs.end(), [&](const ProgramEventInfo& program) {
        return program.ft < range_start || program.ft >= range_end;
      }),
      programs.end());
  if (programs.empty()) failures.throw_if_any();
  return programs;
}

} // namespace radicc
