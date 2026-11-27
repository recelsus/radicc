#pragma once

#include "app/command_options.h"

#include <ctime>
#include <string>

namespace radicc {

struct ResolvedRecord {
  std::string station_id;
  std::string title;
  std::string pfm;
  std::string image_url;
  std::string dir_name;
  std::string ft;    // broadcast start, YYYYMMDDHHMMSS (JST)
  std::string to;    // broadcast end,   YYYYMMDDHHMMSS (JST)
  int duration = 0;  // minutes
  int date_offset = 0;
};

ResolvedRecord resolve_record_command(const CommandOptions& options, int max_timefree_days);
bool is_week_offset_outside_timefree_range(
    const std::string& latest_ft,
    int weeks_back,
    int max_timefree_days,
    std::time_t now);

}  // namespace radicc
