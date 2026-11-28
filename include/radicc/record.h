#pragma once

#include <radicc/log.h>

#include <optional>
#include <string>

namespace radicc {

struct RadikoCredentials {
  std::string user;  // Radiko premium e-mail address
  std::string pass;
};

// The most broadcasts RecordRequest::previous_broadcasts may go back.
constexpr int kMaxPreviousBroadcasts = 30;

// One completed Radiko timefree broadcast to record or resolve.
//
// The broadcast is always looked up in Radiko's programme schedule, which supplies the
// end time and default metadata and confirms that the broadcast exists; it must have
// started within the available timefree range (7 days, or 30 with timefree30).
struct RecordRequest {
  // Identify the broadcast by station ID and start time, or by a timeshift URL
  // (https://radiko.jp/#!/ts/<station>/<YYYYMMDDHHMMSS>). Exactly one form is required.
  std::string station_id;
  std::string ft;  // start time, YYYYMMDDHHMMSS in JST
  std::string url;
  // When 1..kMaxPreviousBroadcasts, target the Nth earlier broadcast with the same
  // schedule title on the same station instead (counted from the broadcast above).
  int previous_broadcasts = 0;

  // Metadata overrides. Empty values use the schedule's title, performer and image.
  // The title also names generated files; artist and title become the m4a tags.
  std::string title;
  std::string artist;
  std::string image_url;

  // Where the file goes: output_dir/subdirectory/filename. output_dir is required.
  // filename defaults to "<title>-YYYYMMDD.m4a", whose date moves back by date_offset
  // days; a given filename must not contain a path and gets ".m4a" when it has no
  // extension. Missing directories are created when recording.
  std::string output_dir;
  std::string subdirectory;
  std::string filename;
  int date_offset = 0;

  // Optional Radiko premium login (area-free streams and the 30-day range). Credentials
  // are passed to curl through stdin and never appear in the process list.
  std::optional<RadikoCredentials> credentials;

  // Progress messages; see radicc/log.h. Defaults to stderr.
  LogCallback log;
};

struct RecordResult {
  std::string station_id;
  std::string title;
  std::string artist;
  std::string image_url;
  std::string ft;  // broadcast start, YYYYMMDDHHMMSS in JST
  std::string to;  // broadcast end,   YYYYMMDDHHMMSS in JST
  int duration_minutes = 0;
  std::string subdirectory;  // sanitised request.subdirectory (empty when not used)
  std::string directory;     // directory of the file, with a trailing '/'
  std::string filename;
  std::string file_path;  // absolute path of the m4a
};

// Records the broadcast. The m4a is written to a temporary file beside the destination
// and moved into place only when complete; on failure nothing is left behind and an
// existing file at the destination is untouched. Throws RadiccError on failure.
RecordResult record(const RecordRequest& request);

// Resolves the broadcast and the destination without recording or touching the
// output directory. It reads only the public schedule and does not log in, so
// credentials are ignored and the broadcast is checked against the longest (30-day)
// range; record() enforces the account's actual range. Throws RadiccError on failure.
RecordResult resolve(const RecordRequest& request);

}  // namespace radicc
