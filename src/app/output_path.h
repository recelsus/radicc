#pragma once

#include <string>

namespace radicc {

struct OutputPaths {
  std::string output_dir;      // output root with a trailing '/'
  std::string dir_name;        // sanitised programme subdirectory (may be empty)
  std::string filename;
  std::string output_path;     // output_dir + dir_name + filename
  std::string absolute_path;
  std::string directory_path;  // directory that contains the file, with a trailing '/'
};

// Output root with a trailing '/': `output_option` (-o) when set, otherwise `default_output_dir`.
std::string resolve_output_root(const std::string& default_output_dir, const std::string& output_option);

// Throws RadiccError unless a file can be created in `directory` or, when it does not
// exist yet, in its nearest existing ancestor (where it would be created). The check
// writes and removes a probe file; it creates no directories.
void ensure_output_directory_writable(const std::string& directory);

// `ft` is the broadcast start (YYYYMMDDHHMMSS); its date names generated files,
// moved back by `date_offset` days.
OutputPaths resolve_output_paths(
    const std::string& default_output_dir,
    const std::string& output_option,
    const std::string& filename_option,
    const std::string& title,
    const std::string& dir_name,
    const std::string& ft,
    int date_offset);

}  // namespace radicc
