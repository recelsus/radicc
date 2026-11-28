#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace radicc {

struct ProgramConfig {
  std::string name;
  std::string id;
  std::string station;
  std::string dir;
  std::string pfm;
  std::string img;
  int date_offset = 0;
};

std::filesystem::path get_program_config_directory();
std::vector<ProgramConfig> load_program_configs(const std::filesystem::path& config_dir);
ProgramConfig select_program_config(
    const std::vector<ProgramConfig>& programs,
    const std::string& name,
    const std::string& id);

}  // namespace radicc
