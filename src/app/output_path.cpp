#include "app/output_path.h"

#include "utils/date.h"
#include "utils/error.h"

#include <filesystem>
#include <string_view>

namespace radicc {
namespace {

std::string with_trailing_separator(std::string value) {
  if (value.empty()) return "./";
  if (value.back() != '/') value += '/';
  return value;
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
    const std::string& ft,
    int date_offset) {
  if (!filename_option.empty()) {
    if (filename_option.find('/') != std::string::npos
        || filename_option.find('\\') != std::string::npos) {
      fail("--filename accepts a filename, not a path.");
    }
    const std::filesystem::path filename_path(filename_option);
    if (filename_path.has_extension() && filename_path.extension() != ".m4a") {
      fail("--filename must use the .m4a extension.");
    }
    std::string filename = sanitize_filename_component(filename_option);
    if (!filename_path.has_extension()) filename += ".m4a";
    return filename;
  }

  std::string ymd = ft.substr(0, 8);
  if (date_offset != 0) {
    const std::string shifted = shift_date8(ymd, -date_offset);
    if (!shifted.empty()) ymd = shifted;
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
    const std::string& ft,
    int date_offset) {
  OutputPaths paths;
  paths.output_dir = with_trailing_separator(output_option.empty() ? default_output_dir : output_option);
  paths.dir_name = dir_name.empty() ? std::string() : sanitize_filename_component(dir_name);
  paths.filename = build_filename(filename_option, title, ft, date_offset);

  paths.directory_path = paths.dir_name.empty() ? paths.output_dir : paths.output_dir + paths.dir_name + "/";
  paths.output_path = paths.directory_path + paths.filename;
  paths.absolute_path = std::filesystem::absolute(paths.output_path).string();
  return paths;
}

}  // namespace radicc
