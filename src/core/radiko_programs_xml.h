#pragma once

#include "core/radiko_programs.h"

#include <functional>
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

// Test hook: when set, schedule requests (daily and weekly) call this with the URL
// instead of going to the network. Pass an empty function to restore the default.
using ScheduleFetcher = std::function<ScheduleFetchResult(const std::string& url)>;
void set_schedule_fetcher_for_testing(ScheduleFetcher fetcher);

// Appends `incoming` to `programs`, keeping one entry per broadcast segment
// (event ID and start time). A duplicate fills fields the kept entry lacks.
void merge_programs(std::vector<ProgramEventInfo>& programs, std::vector<ProgramEventInfo> incoming);
// Uses the schedule image when present, otherwise the first image on the event page.
void fill_program_image_from_event_page(ProgramEventInfo& info);

}  // namespace radicc
