#include "app/output_path.h"
#include "app/common.h"

#include <filesystem>
#include <iomanip>
#include <sstream>
#include <string_view>

namespace radicc {
namespace {

std::string ensure_trailing_separator(const std::filesystem::path& path) {
  std::string value = path.empty() ? std::string("./") : path.string();
  if (value.empty()) value = "./";
  if (value.back() != '/') value += '/';
  return value;
}

std::string build_output_path(const std::string& output_dir, const std::string& dir_name, const std::string& filename) {
  return dir_name.empty() ? (output_dir + filename) : (output_dir + dir_name + "/" + filename);
}

bool is_invalid_filename_char(unsigned char ch) {
  if (ch < 0x20 || ch == 0x7F) return true;
  switch (ch) {
    case '<':
    case '>':
    case ':':
    case '"':
    case '/':
    case '\\':
    case '|':
    case '?':
    case '*':
      return true;
    default:
      return false;
  }
}

std::string sanitize_filename_component(std::string_view value) {
  std::string sanitized;
  sanitized.reserve(value.size());
  for (unsigned char ch : value) {
    if (!is_invalid_filename_char(ch)) sanitized.push_back(static_cast<char>(ch));
  }

  while (!sanitized.empty() && (sanitized.back() == ' ' || sanitized.back() == '.')) {
    sanitized.pop_back();
  }
  return sanitized.empty() ? std::string("untitled") : sanitized;
}

std::string build_filename(
    const std::string& filename_option,
    const std::string& title,
    const std::array<std::string, 3>& datetime,
    int date_offset) {
  if (!filename_option.empty()) {
    if (filename_option.find('/') != std::string::npos
        || filename_option.find('\\') != std::string::npos) {
      throw RadiccError("--filename accepts a filename, not a path.");
    }
    const std::filesystem::path filename_path(filename_option);
    if (filename_path.has_extension() && filename_path.extension() != ".m4a") {
      throw RadiccError("--filename must use the .m4a extension.");
    }
    std::string filename = sanitize_filename_component(filename_option);
    if (!filename_path.has_extension()) filename += ".m4a";
    return filename;
  }

  auto ymd = datetime[0] + datetime[1];
  if (ymd.size() == 8 && date_offset != 0) {
    std::tm t{};
    std::istringstream ss(ymd);
    ss >> std::get_time(&t, "%Y%m%d");
    t.tm_mday -= date_offset;
    std::mktime(&t);
    std::ostringstream os;
    os << std::put_time(&t, "%Y%m%d");
    ymd = os.str();
  }
  return sanitize_filename_component(title) + "-" + ymd + ".m4a";
}

}  // namespace

OutputPaths resolve_output_paths(
    const std::string& default_output_dir,
    const std::string& output_option,
    const std::string& filename_option,
    const std::string& title,
    const std::string& dir_name,
    const std::array<std::string, 3>& datetime,
    int date_offset) {
  OutputPaths paths;
  paths.output_dir = ensure_trailing_separator(output_option.empty() ? default_output_dir : output_option);
  paths.dir_name = dir_name.empty() ? std::string() : sanitize_filename_component(dir_name);
  paths.filename = build_filename(filename_option, title, datetime, date_offset);

  paths.output_path = build_output_path(paths.output_dir, paths.dir_name, paths.filename);
  paths.absolute_path = std::filesystem::absolute(paths.output_path).string();
  paths.directory_path = paths.dir_name.empty() ? paths.output_dir : paths.output_dir + paths.dir_name + "/";
  return paths;
}

}  // namespace radicc
