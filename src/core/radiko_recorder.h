#pragma once
#include "core/radiko_stream.h"

#include <string>

namespace radicc {

struct RecordingMetadata {
  std::string artist;  // pfm
  std::string album;   // programme title
  std::string image_url;
};

// Remuxes the stream plan into an m4a beside `output_path`, then moves it into place.
// Sources are tried in order. Throws RadiccError with the reason on failure; failed
// attempts leave the destination untouched and remove their temporary file.
void record_radiko(
    const RadikoStreamPlan& stream_plan,
    const std::string& output_path,
    const RecordingMetadata& metadata);

// Deletes temporary files of recordings still in progress. Async-signal-safe: call it
// from a SIGINT/SIGTERM handler before the process exits so no partial file is left.
void remove_pending_recordings() noexcept;

} // namespace radicc
