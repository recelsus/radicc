#pragma once

#include "core/radiko_programs.h"

#include <string>
#include <vector>

namespace radicc {

std::vector<ProgramEventInfo> parse_programs_from_xml(const std::string& xml);
// Empty when the arguments are invalid or the request fails.
std::vector<ProgramEventInfo> fetch_daily_programs(const std::string& station_id, const std::string& yyyymmdd);
std::vector<ProgramEventInfo> fetch_weekly_programs(const std::string& station_id);
// Uses the schedule image when present, otherwise the first image on the event page.
void fill_program_image_from_event_page(ProgramEventInfo& info);

}  // namespace radicc
