#pragma once

#include "core/radiko_programs.h"

#include <string>
#include <vector>

namespace radicc {

std::vector<ProgramEventInfo> parse_programs_from_xml(const std::string& xml);
enum class ScheduleFetchStatus {
  ok,           // the schedule was retrieved; it may contain no programmes
  rejected,     // Radiko answered with a non-transient HTTP 4xx error
  http_error,   // Radiko answered with a transient or unclassified HTTP error
  unreachable,  // network failure or curl could not be run
  invalid,      // empty station ID or invalid date; no request is made
};

struct ScheduleFetchResult {
  ScheduleFetchStatus status = ScheduleFetchStatus::invalid;
  std::vector<ProgramEventInfo> programs;  // empty unless status is ok
  bool ok() const { return status == ScheduleFetchStatus::ok; }
};

ScheduleFetchResult fetch_daily_programs(const std::string& station_id, const std::string& yyyymmdd);
ScheduleFetchResult fetch_weekly_programs(const std::string& station_id);
// Uses the schedule image when present, otherwise the first image on the event page.
void fill_program_image_from_event_page(ProgramEventInfo& info);

}  // namespace radicc
