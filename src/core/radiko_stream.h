#pragma once

#include "core/radiko_auth.h"

#include <optional>
#include <string>
#include <vector>

namespace radicc {

struct RadikoStreamChunk {
  std::string url;
  std::string seek;  // start of this chunk, YYYYMMDDHHMMSS (JST)
  int duration_seconds = 0;
};

struct RadikoStreamSource {
  std::vector<RadikoStreamChunk> chunks;
};

struct RadikoStreamPlan {
  std::string area_id;
  std::string request_headers;
  std::vector<RadikoStreamSource> sources;
};

// Radiko answers a timefree request for a range it does not serve yet (in the future,
// or not finalised after a broadcast) with HTTP 200 and a live media playlist: no
// #EXT-X-ENDLIST and segments from the live edge instead of the requested time.
// libav would record that live audio, or wait for it indefinitely.
//
// Returns whether `media_playlist` is a finished playlist for a chunk that starts at
// `expected_start` (YYYYMMDDHHMMSS, JST); otherwise `reason` explains why not.
bool is_complete_timefree_playlist(
    const std::string& media_playlist,
    const std::string& expected_start,
    std::string& reason);

// A media playlist has a target duration; a master playlist does not.
bool is_timefree_media_playlist(const std::string& playlist);

// Fetches the chunk's playlist and, when it is a master, its media playlist
// (credentials through curl's stdin). Returns the problem, or nullopt when the chunk
// is served as requested.
std::optional<std::string> check_timefree_chunk(const RadikoStreamPlan& plan, const RadikoStreamChunk& chunk);

std::optional<RadikoStreamPlan> build_timefree_stream_plan(
    const std::string& station_id,
    const std::string& fromtime,
    const std::string& totime,
    bool is_areafree,
    const RadikoAuthState& auth_state);

}  // namespace radicc
