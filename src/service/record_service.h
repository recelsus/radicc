#pragma once

#include "app/command_options.h"
#include "app/output_path.h"
#include "app/record_resolver.h"

#include <string>

namespace radicc {

struct RecordExecutionResult {
  ResolvedRecord resolved;  // resolved.ft / resolved.to are the start and end times
  OutputPaths paths;
};

// Resolves the broadcast and, unless options.fetch_only is set, records it.
// Throws RadiccError on failure. Progress is logged to stderr only.
RecordExecutionResult execute_record_request(const CommandOptions& options);
std::string build_record_result_json(const CommandOptions& options, const RecordExecutionResult& result);
// The -i or -t value used to select the programme (empty in URL mode).
std::string programme_selector(const CommandOptions& options);

}  // namespace radicc
