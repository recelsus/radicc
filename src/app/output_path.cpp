#include "app/output_path.h"

#include "utils/date.h"
#include "utils/error.h"

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <random>
#include <string_view>
#include <system_error>

#include <fcntl.h>
#include <unistd.h>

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

std::filesystem::path nearest_existing_path(const std::string& directory) {
  std::filesystem::path path = std::filesystem::absolute(directory.empty() ? "." : directory).lexically_normal();
  std::error_code error;
  while (!std::filesystem::exists(path, error) && path.has_relative_path()) {
    path = path.parent_path();
  }
  return path;
}

}  // namespace

std::string resolve_output_root(const std::string& default_output_dir, const std::string& output_option) {
  return with_trailing_separator(output_option.empty() ? default_output_dir : output_option);
}

void ensure_output_directory_writable(const std::string& directory) {
  const std::filesystem::path existing = nearest_existing_path(directory);
  std::error_code error;
  if (!std::filesystem::is_directory(existing, error)) {
    fail("Output path is not a directory: " + existing.string());
  }

  std::random_device random;
  for (int attempt = 0; attempt < 16; ++attempt) {
    const std::string probe = (existing / (".radicc-write-test-" + std::to_string(random()))).string();
    const int fd = open(probe.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd >= 0) {
      close(fd);
      unlink(probe.c_str());
      return;
    }
    if (errno != EEXIST) {
      fail("Output directory is not writable: " + existing.string() + ": " + std::strerror(errno));
    }
  }
  fail("Could not check whether the output directory is writable: " + existing.string());
}

OutputPaths resolve_output_paths(
    const std::string& default_output_dir,
    const std::string& output_option,
    const std::string& filename_option,
    const std::string& title,
    const std::string& dir_name,
    const std::string& ft,
    int date_offset) {
  OutputPaths paths;
  paths.output_dir = resolve_output_root(default_output_dir, output_option);
  paths.dir_name = dir_name.empty() ? std::string() : sanitize_filename_component(dir_name);
  paths.filename = build_filename(filename_option, title, ft, date_offset);

  paths.directory_path = paths.dir_name.empty() ? paths.output_dir : paths.output_dir + paths.dir_name + "/";
  paths.output_path = paths.directory_path + paths.filename;
  paths.absolute_path = std::filesystem::absolute(paths.output_path).string();
  return paths;
}

}  // namespace radicc
