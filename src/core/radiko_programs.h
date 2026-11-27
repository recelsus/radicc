#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace radicc {

struct ProgramEventInfo {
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

// Exact match by station_id and ft (daily schedules first, then weekly).
std::optional<ProgramEventInfo> find_program_by_station_ft(
    const std::string& station_id,
    const std::string& ft);

std::vector<ProgramEventInfo> list_programs_by_station_date(
    const std::string& station_id,
    const std::string& yyyymmdd);

} // namespace radicc
