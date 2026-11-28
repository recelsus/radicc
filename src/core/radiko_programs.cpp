#include "core/radiko_programs.h"

#include "core/radiko_programs_xml.h"
#include "utils/date.h"
#include "utils/error.h"
#include "utils/log.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <limits>
#include <unordered_set>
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

namespace {

// Distinct broadcasts with the original's title that ended by the original's start,
// newest first. Segments of one broadcast share an event ID and count once.
std::vector<const ProgramEventInfo*> distinct_previous_programs(
    const std::vector<ProgramEventInfo>& programs,
    const ProgramEventInfo& original) {
  std::vector<const ProgramEventInfo*> candidates;
  if (original.title.empty() || !is_valid_datetime14(original.ft)) return candidates;
  for (const auto& program : programs) {
    if (program.title != original.title || program.ft >= original.ft || program.to > original.ft) continue;
    if (!original.event_id.empty() && program.event_id == original.event_id) continue;
    if (!is_valid_datetime14(program.ft) || !is_valid_datetime14(program.to)) continue;
    candidates.push_back(&program);
  }
  std::sort(candidates.begin(), candidates.end(), [](const auto* left, const auto* right) {
    return left->ft > right->ft;
  });
  std::unordered_set<std::string> seen_events;
  std::vector<const ProgramEventInfo*> distinct;
  for (const auto* candidate : candidates) {
    const std::string key = candidate->event_id.empty() ? candidate->ft : candidate->event_id;
    if (seen_events.insert(key).second) distinct.push_back(candidate);
  }
  return distinct;
}

// The daily schedule for `yyyymmdd` covers broadcasts from 05:00 that day.
std::string daily_schedule_start(const std::string& yyyymmdd) {
  return yyyymmdd + "050000";
}

}  // namespace

std::optional<ProgramEventInfo> select_previous_program(
    const std::vector<ProgramEventInfo>& programs,
    const ProgramEventInfo& original,
    int previous_broadcasts) {
  if (previous_broadcasts < 1) return std::nullopt;
  const auto distinct = distinct_previous_programs(programs, original);
  if (static_cast<int>(distinct.size()) < previous_broadcasts) return std::nullopt;
  return *distinct[static_cast<std::size_t>(previous_broadcasts - 1)];
}

PreviousSearchResult find_previous_program_by_station_ft(
    const std::string& station_id,
    const std::string& ft,
    int previous_broadcasts,
    int max_timefree_days) {
  PreviousSearchResult result;
  result.searched_days = max_timefree_days;
  if (station_id.empty() || !is_valid_datetime14(ft) || previous_broadcasts < 1
      || max_timefree_days <= 0) return result;

  const std::int64_t cutoff = static_cast<std::int64_t>(std::time(nullptr))
      - static_cast<std::int64_t>(max_timefree_days) * kDaySeconds;
  std::optional<ProgramEventInfo> original;
  std::vector<ProgramEventInfo> programs;

  // Returns true when the Nth broadcast is decided (found or out of range).
  const auto decide = [&]() {
    const auto distinct = distinct_previous_programs(programs, *original);
    result.found_count = static_cast<int>(std::count_if(distinct.begin(), distinct.end(), [&](const auto* program) {
      return to_unixtime_jst(program->ft) >= cutoff;
    }));
    if (static_cast<int>(distinct.size()) < previous_broadcasts) return false;
    ProgramEventInfo selected = *distinct[static_cast<std::size_t>(previous_broadcasts - 1)];
    if (to_unixtime_jst(selected.ft) < cutoff) {
      result.status = PreviousSearchStatus::out_of_range;
      return true;
    }
    fill_program_image_from_event_page(selected);
    result.status = PreviousSearchStatus::found;
    result.program = std::move(selected);
    return true;
  };

  std::string next_daily_date;
  auto weekly = fetch_weekly_programs(station_id);
  if (weekly.ok()) {
    for (const auto& program : weekly.programs) {
      if (program.ft == ft) {
        original = program;
        break;
      }
    }
    if (original) {
      merge_programs(programs, std::move(weekly.programs));
      if (decide()) return result;
      // Continue with the weekly schedule's oldest day: its daily schedule is fetched
      // as well and merged, so a weekly schedule that starts mid-day leaves no gap.
      const auto earliest = std::min_element(
          programs.begin(), programs.end(),
          [](const ProgramEventInfo& left, const ProgramEventInfo& right) { return left.ft < right.ft; });
      next_daily_date = earliest->ft.substr(0, 8);
    }
  }

  if (!original) {
    // The original is in the daily schedule of its date or, before 05:00, of the day before.
    const std::string start_date = ft.substr(0, 8);
    std::vector<std::pair<std::string, ScheduleFetchResult>> failed;
    for (const auto& date : {start_date, shift_date8(start_date, -1)}) {
      auto daily = fetch_daily_programs(station_id, date);
      if (!daily.ok()) {
        failed.emplace_back(date, std::move(daily));
        continue;
      }
      for (const auto& program : daily.programs) {
        if (program.ft == ft) original = program;
      }
      merge_programs(programs, std::move(daily.programs));
    }
    // A missing schedule is harmless when it cannot change the count: all of its
    // broadcasts start after the original, or it ends before the Nth earlier broadcast
    // already found (nothing in it can rank between that broadcast and the original).
    ScheduleFailures failures(station_id);
    if (!original) {
      for (const auto& entry : failed) failures.accept(entry.second);
      failures.throw_if_any();
      fail("Original broadcast not found in the Radiko schedule: " + station_id + " " + ft);
    }
    const auto distinct = distinct_previous_programs(programs, *original);
    const ProgramEventInfo* nth = static_cast<int>(distinct.size()) >= previous_broadcasts
        ? distinct[static_cast<std::size_t>(previous_broadcasts - 1)] : nullptr;
    for (const auto& [date, daily] : failed) {
      const bool after_original = daily_schedule_start(date) >= original->ft;
      const bool before_nth = nth && daily_schedule_start(shift_date8(date, 1)) <= nth->ft;
      if (!after_original && !before_nth) failures.accept(daily);
    }
    failures.throw_if_any();
    if (decide()) return result;
    next_daily_date = shift_date8(start_date, -2);
  }

  for (std::string date = next_daily_date; !date.empty(); date = shift_date8(date, -1)) {
    const std::string next_date = shift_date8(date, 1);
    if (to_unixtime_jst(daily_schedule_start(next_date)) < cutoff) break;
    auto daily = fetch_daily_programs(station_id, date);
    ScheduleFailures failures(station_id);
    if (!failures.accept(daily)) failures.throw_if_any();
    merge_programs(programs, std::move(daily.programs));
    if (decide()) return result;
  }
  result.status = PreviousSearchStatus::not_enough;
  return result;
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

  // The nearest candidate is reliable only if every schedule was read: a missing day
  // could hold a closer broadcast (e.g. a daily programme on the expected day).
  failures.throw_if_any();
  auto selected = select_program_weeks_before(programs, title, latest_ft, weeks_back);
  if (selected) fill_program_image_from_event_page(*selected);
  return selected;
}

std::optional<ProgramEventInfo> select_program_days_before(
    const std::vector<ProgramEventInfo>& programs,
    const std::string& title,
    const std::string& latest_ft,
    int days_back) {
  if (title.empty() || !is_valid_datetime14(latest_ft)
      || days_back < 1) return std::nullopt;
  const std::string target_date = shift_date8(latest_ft.substr(0, 8), -days_back);
  const std::int64_t expected_time = to_unixtime_jst(latest_ft)
      - static_cast<std::int64_t>(days_back) * kDaySeconds;

  const ProgramEventInfo* best = nullptr;
  std::int64_t best_distance = std::numeric_limits<std::int64_t>::max();
  for (const auto& program : programs) {
    if (program.title != title || program.ft.substr(0, 8) != target_date) continue;
    const std::int64_t start_time = to_unixtime_jst(program.ft);
    const std::int64_t end_time = to_unixtime_jst(program.to);
    if (start_time < 0 || end_time <= start_time || program.to > latest_ft) continue;
    const std::int64_t distance = std::llabs(start_time - expected_time);
    if (!best || distance < best_distance || (distance == best_distance && program.ft < best->ft)) {
      best = &program;
      best_distance = distance;
    }
  }
  if (!best) return std::nullopt;
  return *best;
}

std::optional<ProgramEventInfo> find_program_days_before(
    const std::string& station_id,
    const std::string& title,
    const std::string& latest_ft,
    int days_back) {
  if (station_id.empty() || !is_valid_datetime14(latest_ft)
      || days_back < 1) return std::nullopt;
  const std::string target_date = shift_date8(latest_ft.substr(0, 8), -days_back);
  ScheduleFailures failures(station_id);
  std::vector<ProgramEventInfo> programs;
  // A broadcast before 05:00 belongs to the previous programme day.
  for (const auto& date : {target_date, shift_date8(target_date, -1)}) {
    auto daily = fetch_daily_programs(station_id, date);
    if (!failures.accept(daily)) continue;
    programs.insert(programs.end(), daily.programs.begin(), daily.programs.end());
  }
  // As for weeks: a missing schedule could hold the broadcast on the target date.
  failures.throw_if_any();
  auto selected = select_program_days_before(programs, title, latest_ft, days_back);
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

  log_warning(std::string("Date schedule was ") + (daily.ok() ? "empty" : "unavailable")
      + "; falling back to weekly schedule: " + station_id + " " + yyyymmdd);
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
