#include "app/record_command.h"

#include "service/record_service.h"

#include <iostream>

namespace radicc {

int run_record_command(const CommandOptions& options) {
  const auto result = execute_record_request(options);

  if (options.json_output) {
    std::cout << build_record_result_json(options, result) << std::endl;
    return 0;
  }

  const auto& resolved = result.resolved;
  const std::string selector = programme_selector(options);
  std::cout << "\n";
  if (!selector.empty()) std::cout << "ID: " << selector << "\n";
  std::cout << "Station: " << resolved.station_id << "\n";
  std::cout << "Time: " << resolved.ft << " - " << resolved.to << "\n";
  std::cout << "Duration: " << resolved.duration << " minutes\n";
  std::cout << "Output File: " << result.paths.filename << "\n";
  std::cout << "pfm: " << resolved.pfm << "\n";
  if (!result.paths.dir_name.empty()) std::cout << "dir: " << result.paths.dir_name << "\n";
  std::cout << "Directory: " << result.paths.directory_path << "\n\n";
  if (!resolved.image_url.empty()) std::cout << "(image url)   " << resolved.image_url << "\n";
  std::cout << (options.fetch_only ? "Fetch completed; recording was skipped.\n"
                                   : "Recording completed successfully.\n");
  return 0;
}

}  // namespace radicc
