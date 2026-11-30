#pragma once

#include "cli/command_options.h"
#include "cli/program_config.h"
#include "core/radiko_programs.h"

#include <string>
#include <vector>

namespace radicc {

struct BroadcastSlot {
  std::string weekday;
  std::string time;
};

// All weekly slots with the configured station and exact schedule title.
std::vector<BroadcastSlot> weekly_broadcast_slots(
    const ProgramConfig& config,
    const std::vector<ProgramEventInfo>& programs);

int run_list_command(const CommandOptions& options);

}  // namespace radicc
