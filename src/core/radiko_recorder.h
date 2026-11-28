#pragma once
#include "core/radiko_stream.h"

#include <radicc/error.h>

#include <string>

namespace radicc {

struct RecordingMetadata {
  std::string artist;  // pfm
  std::string album;   // programme title
  std::string image_url;
};

// Raised only when every stream source failed while opening or reading audio input.
class StreamAccessError : public RadiccError {
 public:
  using RadiccError::RadiccError;
};

// Remuxes the stream plan into an m4a beside `output_path`, then moves it into place.
// Sources are tried in order. Throws RadiccError with the reason on failure, or
// StreamAccessError when all sources fail while reading input. Failed attempts leave
// the destination untouched and remove their temporary file.
void record_radiko(
    const RadikoStreamPlan& stream_plan,
    const std::string& output_path,
    const RecordingMetadata& metadata);

// remove_pending_recordings() is declared in <radicc/cancellation.h>.

} // namespace radicc
