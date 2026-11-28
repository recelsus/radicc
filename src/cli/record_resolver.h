#pragma once

#include "cli/command_options.h"

#include <radicc/record.h>

#include <ctime>
#include <string>

namespace radicc {

// Turns the CLI options into a library request: reads the environment, and for -t/-i
// finds the configured programme's latest (or -Nw) broadcast in the schedule.
// The library then validates and resolves that broadcast again on its own.
RecordRequest build_record_request(const CommandOptions& options);

// The -i or -t value used to select the programme (empty in URL mode).
std::string programme_selector(const CommandOptions& options);

bool is_week_offset_outside_timefree_range(
    const std::string& latest_ft,
    int weeks_back,
    int max_timefree_days,
    std::time_t now);

}  // namespace radicc
