#pragma once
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

// Start time of the latest completed programme with an exact title match.
std::optional<std::string> find_latest_completed_weekly_ft(
    const std::string& station_id,
    const std::string& title);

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
