#include "cli/record_command.h"

#include "cli/record_resolver.h"
#include "utils/text.h"

#include <radicc/record.h>

#include <iostream>
#include <sstream>

namespace radicc {
namespace {

// Progress goes to stderr. With --json only warnings and errors are shown, so that
// scripts reading stdout get a quiet run.
LogCallback make_cli_logger(bool json_output) {
  return [json_output](LogLevel level, const std::string& message) {
    if (json_output && level == LogLevel::info) return;
    std::cerr << message << std::endl;
  };
}

std::string build_record_result_json(const CommandOptions& options, const RecordResult& result) {
  std::ostringstream json;
  json << '{'
       << "\"id\":\"" << json_escape(programme_selector(options)) << "\","
       << "\"station_id\":\"" << json_escape(result.station_id) << "\","
       << "\"start_time\":\"" << json_escape(result.ft) << "\","
       << "\"end_time\":\"" << json_escape(result.to) << "\","
       << "\"duration_minutes\":" << result.duration_minutes << ','
       << "\"output_file\":\"" << json_escape(result.filename) << "\","
       << "\"filepath\":\"" << json_escape(result.file_path) << "\","
       << "\"title\":\"" << json_escape(result.title) << "\","
       << "\"dir\":\"" << json_escape(result.subdirectory) << "\","
       << "\"directory\":\"" << json_escape(result.directory) << "\","
       << "\"pfm\":\"" << json_escape(result.artist) << "\","
       << "\"image_url\":\"" << json_escape(result.image_url) << "\","
       << "\"date\":\"" << json_escape(result.ft.substr(0, 8)) << "\","
       << "\"fetch_only\":" << (options.fetch_only ? "true" : "false")
       << '}';
  return json.str();
}

}  // namespace

int run_record_command(const CommandOptions& options) {
  RecordRequest request = build_record_request(options);
  request.log = make_cli_logger(options.json_output);
  const RecordResult result = options.fetch_only ? resolve(request) : record(request);

  if (options.json_output) {
    std::cout << build_record_result_json(options, result) << std::endl;
    return 0;
  }

  const std::string selector = programme_selector(options);
  std::cout << "\n";
  if (!selector.empty()) std::cout << "ID: " << selector << "\n";
  std::cout << "Station: " << result.station_id << "\n";
  std::cout << "Time: " << result.ft << " - " << result.to << "\n";
  std::cout << "Duration: " << result.duration_minutes << " minutes\n";
  std::cout << "Output File: " << result.filename << "\n";
  std::cout << "pfm: " << result.artist << "\n";
  if (!result.subdirectory.empty()) std::cout << "dir: " << result.subdirectory << "\n";
  std::cout << "Directory: " << result.directory << "\n\n";
  if (!result.image_url.empty()) std::cout << "(image url)   " << result.image_url << "\n";
  std::cout << (options.fetch_only ? "Fetch completed; recording was skipped.\n"
                                   : "Recording completed successfully.\n");
  return 0;
}

}  // namespace radicc
