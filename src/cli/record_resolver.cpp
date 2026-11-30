#include "cli/record_resolver.h"

#include "cli/environment.h"
#include "cli/program_config.h"
#include "core/output_path.h"
#include "core/radiko_programs.h"
#include "utils/error.h"
#include "utils/text.h"

#include <cstdlib>
#include <filesystem>

namespace radicc {
namespace {

void validate_selection(const CommandOptions& options) {
  const int selectors = !options.target.empty() + !options.id.empty() + !options.url.empty();
  if (selectors > 1) fail("Use only one of -t <name>, -i <id>, or --url.");
  if (selectors == 0) fail("Provide -t <name>, -i <id>, or --url.");
  if (options.previous_broadcasts < 0 || options.previous_broadcasts > kMaxPreviousBroadcasts) {
    fail("Previous broadcast count must be between 0 and "
        + std::to_string(kMaxPreviousBroadcasts) + ".");
  }
}

// Fills station_id, ft and the configured metadata for -t/-i.
void apply_program_config(const CommandOptions& options, RecordRequest& request) {
  const auto programs = load_program_configs(get_program_config_directory());
  const auto config = select_program_config(programs, options.target, options.id);
  const std::string title = decode_xml_entities(config.name);

  apply_configured_directory(config.dir, !options.output.empty(), request);
  if (!options.fetch_only) ensure_output_directory_writable(request.output_dir);

  const auto latest_ft = find_latest_completed_weekly_ft(config.station, title);
  if (!latest_ft) fail("Latest completed broadcast not found for the configured programme.");
  request.station_id = config.station;
  request.ft = *latest_ft;
  request.previous_broadcasts = options.previous_broadcasts;
  request.title = title;
  request.artist = config.pfm;
  request.image_url = config.img;
  if (!options.date_offset_set) request.date_offset = config.date_offset;
}

}  // namespace

void apply_configured_directory(
    const std::string& configured_dir,
    bool output_override,
    RecordRequest& request) {
  if (configured_dir.empty()) return;
  std::string directory = configured_dir;
  if (directory.front() == '~') {
    if (directory.size() > 1 && directory[1] != '/') {
      fail("Programme dir supports only ~/ for home-relative paths.");
    }
    if (output_override) {
      request.subdirectory.clear();
      return;
    }
    const char* home = std::getenv("HOME");
    if (!home || !*home) fail("HOME is required for a programme dir beginning with ~.");
    directory = std::string(home) + directory.substr(1);
  }
  if (std::filesystem::path(directory).is_absolute()) {
    if (!output_override) request.output_dir = directory;
    request.subdirectory.clear();
    return;
  }
  if (directory.find('/') != std::string::npos || directory.find('\\') != std::string::npos) {
    fail("Relative programme dir must be one directory name; use an absolute or ~/ path for a full destination.");
  }
  request.subdirectory = directory;
}

std::string programme_selector(const CommandOptions& options) {
  return options.id.empty() ? options.target : options.id;
}

RecordRequest build_record_request(const CommandOptions& options) {
  validate_selection(options);

  RecordRequest request;
  request.output_dir = options.output.empty() ? default_output_directory() : options.output;
  request.filename = options.filename;
  request.date_offset = options.date_offset;
  // Only recording logs in; resolve() (fetch) reads the public schedule.
  if (!options.fetch_only) request.credentials = read_radiko_credentials();

  if (!options.url.empty()) {
    request.url = options.url;
    request.previous_broadcasts = options.previous_broadcasts;
    return request;
  }
  apply_program_config(options, request);
  return request;
}

}  // namespace radicc
