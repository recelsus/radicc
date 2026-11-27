#include "core/program_config.h"

#include "app/common.h"
#include "utils/env_loader.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <fstream>
#include <set>
#include <system_error>
#include <utility>

namespace radicc {
namespace {

std::string trim(std::string value) {
  const auto is_space = [](unsigned char ch) { return std::isspace(ch) != 0; };
  value.erase(value.begin(), std::find_if(value.begin(), value.end(), [&](char ch) {
    return !is_space(static_cast<unsigned char>(ch));
  }));
  value.erase(std::find_if(value.rbegin(), value.rend(), [&](char ch) {
    return !is_space(static_cast<unsigned char>(ch));
  }).base(), value.end());
  return value;
}

std::string parse_value(std::string value, const std::filesystem::path& path, std::size_t line_number) {
  value = trim(std::move(value));
  if (value.empty()) return value;
  if (value.front() == '"' || value.front() == '\'') {
    if (value.size() < 2 || value.back() != value.front()) {
      throw RadiccError(path.string() + ":" + std::to_string(line_number) + ": unmatched quote");
    }
    return value.substr(1, value.size() - 2);
  }
  return value;
}

int parse_date_offset(const std::string& value, const std::filesystem::path& path, std::size_t line_number) {
  int offset = 0;
  const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), offset);
  if (error != std::errc{} || end != value.data() + value.size() || offset < 0) {
    throw RadiccError(path.string() + ":" + std::to_string(line_number)
        + ": date_offset must be a non-negative integer");
  }
  return offset;
}

ProgramConfig parse_program_file(const std::filesystem::path& path) {
  std::ifstream file(path);
  if (!file) throw RadiccError("Cannot open programme config: " + path.string());

  ProgramConfig config;
  std::set<std::string> seen_keys;
  std::string line;
  std::size_t line_number = 0;
  while (std::getline(file, line)) {
    ++line_number;
    line = trim(std::move(line));
    if (line.empty() || line.front() == '#') continue;
    const auto colon = line.find(':');
    if (colon == std::string::npos) {
      throw RadiccError(path.string() + ":" + std::to_string(line_number) + ": expected key: value");
    }
    const std::string key = trim(line.substr(0, colon));
    const std::string value = parse_value(line.substr(colon + 1), path, line_number);
    if (!seen_keys.insert(key).second) {
      throw RadiccError(path.string() + ":" + std::to_string(line_number) + ": duplicate key: " + key);
    }
    if (key == "name") config.name = value;
    else if (key == "id") config.id = value;
    else if (key == "station") config.station = value;
    else if (key == "dir") config.dir = value;
    else if (key == "pfm") config.pfm = value;
    else if (key == "img") config.img = value;
    else if (key == "date_offset") config.date_offset = parse_date_offset(value, path, line_number);
    else throw RadiccError(path.string() + ":" + std::to_string(line_number) + ": unknown key: " + key);
  }
  if (!file.eof()) throw RadiccError("Failed to read programme config: " + path.string());
  if (config.name.empty() || config.station.empty()) {
    throw RadiccError(path.string() + ": name and station are required");
  }
  return config;
}

}  // namespace

std::filesystem::path get_program_config_directory() {
  return std::filesystem::path(get_config_path_for_env("")).lexically_normal();
}

std::vector<ProgramConfig> load_program_configs(const std::filesystem::path& config_dir) {
  std::error_code error;
  if (!std::filesystem::is_directory(config_dir, error)) {
    throw RadiccError("Programme config directory does not exist: " + config_dir.string());
  }

  std::vector<std::filesystem::path> paths;
  for (std::filesystem::directory_iterator it(config_dir, error), end; it != end; it.increment(error)) {
    if (error) break;
    if (it->is_regular_file(error) && it->path().extension() == ".conf") {
      paths.push_back(it->path());
    }
    if (error) break;
  }
  if (error) throw RadiccError("Failed to scan programme config directory: " + error.message());
  std::sort(paths.begin(), paths.end());

  std::vector<ProgramConfig> programs;
  programs.reserve(paths.size());
  for (const auto& path : paths) programs.push_back(parse_program_file(path));
  return programs;
}

ProgramConfig select_program_config(
    const std::vector<ProgramConfig>& programs,
    const std::string& name,
    const std::string& id) {
  const ProgramConfig* selected = nullptr;
  for (const auto& program : programs) {
    const bool matches = !name.empty() ? program.name == name : !id.empty() && program.id == id;
    if (!matches) continue;
    if (selected) throw RadiccError("Multiple programme configs match: " + (name.empty() ? id : name));
    selected = &program;
  }
  if (!selected) throw RadiccError("Programme config not found: " + (name.empty() ? id : name));
  return *selected;
}

}  // namespace radicc
