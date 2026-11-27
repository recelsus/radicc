#pragma once
#include <optional>
#include <string>

namespace radicc {

struct TimefreeUrl {
  std::string station_id;
  std::string ft;  // YYYYMMDDHHMMSS (JST)
};

std::optional<TimefreeUrl> parse_radiko_url(const std::string& url);
std::string build_timefree_url(const std::string& station_id, const std::string& ft);

} // namespace radicc
