#include "core/url_parser.h"

#include <regex>

namespace radicc {

std::optional<TimefreeUrl> parse_radiko_url(const std::string& url) {
  static const std::regex url_pattern(R"(https://radiko\.jp/#!/ts/([^/]+)/(\d{14}))");
  std::smatch match;
  if (!std::regex_search(url, match, url_pattern)) return std::nullopt;
  return TimefreeUrl{match[1].str(), match[2].str()};
}

std::string build_timefree_url(const std::string& station_id, const std::string& ft) {
  if (station_id.empty() || ft.size() != 14) return {};
  return "https://radiko.jp/#!/ts/" + station_id + "/" + ft;
}

} // namespace radicc
