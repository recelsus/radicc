#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace radicc {

struct ProgramEventInfo {
  std::string event_id;  // identifies one broadcast; split segments share it
  std::string event_url;
  std::string image_url;
  std::string ft;     // start datetime yyyymmddHHMMSS
  std::string to;     // end   datetime yyyymmddHHMMSS
  std::string pfm;    // performer/personality
  std::string title;  // program title (from XML)
};

constexpr int kMaxWeeksBack = 4;
bool is_valid_weeks_back(int weeks_back);
// Unix time `weeks_back` weeks before `latest_ft`, or -1 when either argument is invalid.
std::int64_t weeks_before_unixtime(const std::string& latest_ft, int weeks_back);

// Latest completed programme in the weekly schedule with an exact title match.
std::optional<ProgramEventInfo> find_nearest_weekly_program_info(
    const std::string& station_id,
    const std::string& title);

std::optional<ProgramEventInfo> select_program_weeks_before(
    const std::vector<ProgramEventInfo>& programs,
    const std::string& title,
    const std::string& latest_ft,
    int weeks_back);

std::optional<ProgramEventInfo> find_program_weeks_before(
    const std::string& station_id,
    const std::string& title,
    const std::string& latest_ft,
    int weeks_back);

// Finds the same programme on the calendar date `days_back` days before latest_ft.
std::optional<ProgramEventInfo> select_program_days_before(
    const std::vector<ProgramEventInfo>& programs,
    const std::string& title,
    const std::string& latest_ft,
    int days_back);
std::optional<ProgramEventInfo> find_program_days_before(
    const std::string& station_id,
    const std::string& title,
    const std::string& latest_ft,
    int days_back);

// Exact match by station_id and ft (daily schedules first, then weekly).
std::optional<ProgramEventInfo> find_program_by_station_ft(
    const std::string& station_id,
    const std::string& ft);

enum class PreviousSearchStatus {
  found,         // `program` is the Nth earlier broadcast and within the range
  not_enough,    // fewer than N earlier broadcasts exist in the schedules searched
  out_of_range,  // the Nth earlier broadcast exists but is older than the range
};

struct PreviousSearchResult {
  PreviousSearchStatus status = PreviousSearchStatus::not_enough;
  std::optional<ProgramEventInfo> program;  // set when found
  int found_count = 0;    // distinct earlier broadcasts within the range (for not_enough)
  int searched_days = 0;  // the range searched, in days
};

// Finds the Nth distinct broadcast before `ft`, matching the original title. The weekly
// schedule is read first, then older daily schedules within `max_timefree_days`.
// A schedule that could not be fetched is never skipped silently: it throws
// RadiccError unless every broadcast it could contain starts after the original.
PreviousSearchResult find_previous_program_by_station_ft(
    const std::string& station_id,
    const std::string& ft,
    int previous_broadcasts,
    int max_timefree_days);
std::optional<ProgramEventInfo> select_previous_program(
    const std::vector<ProgramEventInfo>& programs,
    const ProgramEventInfo& original,
    int previous_broadcasts);

std::vector<ProgramEventInfo> list_programs_by_station_date(
    const std::string& station_id,
    const std::string& yyyymmdd);

} // namespace radicc
