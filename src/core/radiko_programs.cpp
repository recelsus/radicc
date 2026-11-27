#include "core/radiko_programs.h"

#include "core/radiko_programs_xml.h"
#include "utils/date.h"

#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <limits>

namespace radicc {
namespace {

bool is_basic_date8(const std::string& value) {
  if (value.size() != 8) return false;
  for (char ch : value) {
    if (ch < '0' || ch > '9') return false;
  }
  return true;
}

std::optional<ProgramEventInfo> find_program_by_station_ft_in_date_xml(
    const std::string& station_id,
    const std::string& yyyymmdd,
    const std::string& ft) {
  if (station_id.empty() || !is_basic_date8(yyyymmdd) || ft.size() != 14) return std::nullopt;
  const std::string xml = fetch_programs_xml("https://radiko.jp/v3/program/station/date/" + yyyymmdd + "/" + station_id + ".xml");
  if (xml.empty()) return std::nullopt;
  for (auto program : parse_programs_from_xml(xml)) {
    if (program.ft == ft) {
      fill_program_image_from_event_page(program);
      return program;
    }
  }
  return std::nullopt;
}

}  // namespace

std::optional<ProgramEventInfo> find_program_by_station_ft(
    const std::string& station_id,
    const std::string& ft) {
  if (station_id.empty() || ft.size() != 14) return std::nullopt;

  const std::string ft_date = ft.substr(0, 8);
  if (auto info = find_program_by_station_ft_in_date_xml(station_id, ft_date, ft)) return info;

  const std::string previous_date = shift_date8(ft_date, -1);
  if (!previous_date.empty()) {
    if (auto info = find_program_by_station_ft_in_date_xml(station_id, previous_date, ft)) return info;
  }

  const std::string xml = fetch_programs_xml("https://radiko.jp/v3/program/station/weekly/" + station_id + ".xml");
  if (xml.empty()) return std::nullopt;
  for (auto program : parse_programs_from_xml(xml)) {
    if (program.ft == ft) {
      fill_program_image_from_event_page(program);
      return program;
    }
  }
  return std::nullopt;
}

std::optional<ProgramEventInfo> find_nearest_weekly_program_info(
    const std::string& station_id,
    const std::string& title) {
  if (station_id.empty() || title.empty()) return std::nullopt;
  const std::string xml = fetch_programs_xml("https://radiko.jp/v3/program/station/weekly/" + station_id + ".xml");
  if (xml.empty()) return std::nullopt;

  auto programs = parse_programs_from_xml(xml);
  const std::string now = from_unixtime_jst(std::time(nullptr));

  ProgramEventInfo* best = nullptr;
  for (auto& program : programs) {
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
  if (title.empty() || !is_valid_datetime14(latest_ft) || weeks_back < 1 || weeks_back > 4) {
    return std::nullopt;
  }
  const std::int64_t latest_time = to_unixtime_jst(latest_ft);
  const std::int64_t expected_time = latest_time - static_cast<std::int64_t>(weeks_back) * 7 * 86400;
  const ProgramEventInfo* best = nullptr;
  std::int64_t best_distance = std::numeric_limits<std::int64_t>::max();
  for (const auto& program : programs) {
    if (program.title != title || !is_valid_datetime14(program.ft) || !is_valid_datetime14(program.to)) {
      continue;
    }
    const std::int64_t start_time = to_unixtime_jst(program.ft);
    const std::int64_t end_time = to_unixtime_jst(program.to);
    const std::int64_t distance = std::llabs(start_time - expected_time);
    if (end_time <= start_time || end_time > latest_time || distance > 86400) continue;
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
  if (station_id.empty() || !is_valid_datetime14(latest_ft) || weeks_back < 1 || weeks_back > 4) {
    return std::nullopt;
  }
  const std::int64_t expected_time = to_unixtime_jst(latest_ft)
      - static_cast<std::int64_t>(weeks_back) * 7 * 86400;
  const std::string expected_ft = from_unixtime_jst(expected_time);
  if (expected_ft.size() != 14) return std::nullopt;

  const std::string expected_date = expected_ft.substr(0, 8);
  const std::vector<std::string> dates = {
      shift_date8(expected_date, -1),
      expected_date,
      shift_date8(expected_date, 1),
  };
  std::vector<ProgramEventInfo> programs;
  for (const auto& date : dates) {
    if (date.empty()) continue;
    const std::string xml = fetch_programs_xml(
        "https://radiko.jp/v3/program/station/date/" + date + "/" + station_id + ".xml");
    if (xml.empty()) continue;
    auto daily_programs = parse_programs_from_xml(xml);
    programs.insert(programs.end(), daily_programs.begin(), daily_programs.end());
  }

  auto selected = select_program_weeks_before(programs, title, latest_ft, weeks_back);
  if (selected) fill_program_image_from_event_page(*selected);
  return selected;
}

}  // namespace radicc
