#include "core/radiko_stream.h"

#include "core/radiko_http.h"
#include "utils/date.h"
#include "utils/log.h"

#include <cstdint>
#include <cstdlib>
#include <optional>
#include <random>
#include <regex>
#include <sstream>

namespace radicc {
namespace {

std::string generate_lsid() {
  static constexpr char kHex[] = "0123456789abcdef";
  std::random_device rd;
  std::mt19937 gen(rd());
  std::uniform_int_distribution<int> dist(0, 15);

  std::string value;
  value.reserve(32);
  for (int i = 0; i < 32; ++i) value.push_back(kHex[dist(gen)]);
  return value;
}

std::vector<std::string> extract_playlist_create_urls(
    const std::string& xml,
    bool areafree) {
  std::vector<std::string> urls;
  const std::string needle = areafree ? "areafree=\"1\"" : "areafree=\"0\"";
  std::regex url_re(R"(<url\b([^>]*)>([\s\S]*?)</url>)");
  std::regex playlist_re(R"(<playlist_create_url>([\s\S]*?)</playlist_create_url>)");
  std::smatch m;
  auto begin = xml.cbegin();
  auto end = xml.cend();
  while (std::regex_search(begin, end, m, url_re)) {
    const std::string attrs = m[1].str();
    const std::string inner = m[2].str();
    if (attrs.find("timefree=\"1\"") == std::string::npos || attrs.find(needle) == std::string::npos) {
      begin = m.suffix().first;
      continue;
    }
    std::smatch mp;
    if (std::regex_search(inner, mp, playlist_re)) {
      urls.push_back(trim_crlf(mp[1].str()));
    }
    begin = m.suffix().first;
  }
  return urls;
}

int compute_chunk_length(int remaining_seconds) {
  if (remaining_seconds >= 300) return 300;
  if (remaining_seconds % 5 == 0) return remaining_seconds;
  return ((remaining_seconds / 5) + 1) * 5;
}

std::string url_origin(const std::string& url) {
  const std::size_t scheme_end = url.find("://");
  if (scheme_end == std::string::npos) return {};
  const std::size_t path_start = url.find('/', scheme_end + 3);
  return path_start == std::string::npos ? url : url.substr(0, path_start);
}

// The served audio may start a little after the requested second.
constexpr std::int64_t kPlaylistStartToleranceSeconds = 30;

// "2026-11-29T04:00:00.034+09:00" -> "20261129040000"; empty unless it is in JST.
std::string program_date_time_jst(const std::string& value) {
  if (value.size() < 19 || value.find("+09:00") == std::string::npos) return {};
  std::string digits;
  for (std::size_t i = 0; i < 19; ++i) {
    if (value[i] >= '0' && value[i] <= '9') digits.push_back(value[i]);
  }
  return digits.size() == 14 ? digits : std::string();
}

std::optional<std::string> fetch_playlist(const std::string& url, const std::string& request_headers) {
  std::string config;
  std::istringstream headers(request_headers);
  for (std::string line; std::getline(headers, line);) {
    line = trim_crlf(line);
    if (!line.empty()) config += curl_config_option("header", line);
  }
  config += curl_config_option("url", url);
  return curl_text({"curl", "--silent", "--fail", "--location", "--connect-timeout", "15",
      "--max-time", "30", "--config", "-"}, config);
}

}  // namespace

bool is_timefree_media_playlist(const std::string& playlist) {
  return playlist.find("#EXT-X-TARGETDURATION:") != std::string::npos;
}

bool is_complete_timefree_playlist(
    const std::string& media_playlist,
    const std::string& expected_start,
    std::string& reason) {
  if (media_playlist.find("#EXTM3U") == std::string::npos) {
    reason = "the timefree playlist is not an HLS playlist";
    return false;
  }
  if (media_playlist.find("#EXT-X-ENDLIST") == std::string::npos) {
    reason = "Radiko returned a live playlist instead of the requested time "
        "(the broadcast is not available in timefree yet)";
    return false;
  }
  const std::string tag = "#EXT-X-PROGRAM-DATE-TIME:";
  const std::size_t position = media_playlist.find(tag);
  if (position == std::string::npos) {
    reason = "the timefree playlist has no programme date-time to verify the requested audio";
    return false;
  }
  const std::size_t end = media_playlist.find_first_of("\r\n", position);
  const std::string served = program_date_time_jst(
      media_playlist.substr(position + tag.size(), end == std::string::npos ? std::string::npos : end - position - tag.size()));
  const std::int64_t served_time = to_unixtime_jst(served);
  const std::int64_t expected_time = to_unixtime_jst(expected_start);
  if (served_time < 0 || expected_time < 0) {
    reason = "the timefree playlist has an invalid programme date-time";
    return false;
  }
  if (std::llabs(served_time - expected_time) > kPlaylistStartToleranceSeconds) {
    reason = "Radiko served audio from " + served + " instead of " + expected_start;
    return false;
  }
  return true;
}

std::optional<std::string> check_timefree_chunk(const RadikoStreamPlan& plan, const RadikoStreamChunk& chunk) {
  const auto master = fetch_playlist(chunk.url, plan.request_headers);
  if (!master) return "could not fetch the timefree playlist";
  // Some playlist URLs return media directly. Its absolute segment URLs are not
  // variant playlist URLs and must not be fetched as playlists.
  if (is_timefree_media_playlist(*master)) {
    std::string reason;
    if (!is_complete_timefree_playlist(*master, chunk.seek, reason)) return reason;
    return std::nullopt;
  }
  std::string media_url;
  std::istringstream lines(*master);
  for (std::string line; std::getline(lines, line);) {
    line = trim_crlf(line);
    if (line.rfind("http", 0) == 0) {
      media_url = line;
      break;
    }
  }
  if (media_url.empty()) return "the timefree master playlist has no media URL";
  const auto media = fetch_playlist(media_url, plan.request_headers);
  if (!media) return "could not fetch the timefree media playlist";
  std::string reason;
  if (!is_complete_timefree_playlist(*media, chunk.seek, reason)) return reason;
  return std::nullopt;
}

std::optional<RadikoStreamPlan> build_timefree_stream_plan(
    const std::string& station_id,
    const std::string& fromtime,
    const std::string& totime,
    bool is_areafree,
    const RadikoAuthState& auth_state) {
  if (station_id.empty() || !is_valid_datetime14(fromtime) || !is_valid_datetime14(totime)) {
    return std::nullopt;
  }

  const auto xml = curl_get_text("https://radiko.jp/v3/station/stream/pc_html5/" + station_id + ".xml");
  if (!xml) return std::nullopt;

  const auto playlist_urls = extract_playlist_create_urls(*xml, is_areafree);
  if (playlist_urls.empty()) return std::nullopt;

  const std::int64_t start_unixtime = to_unixtime_jst(fromtime);
  const std::int64_t end_unixtime = to_unixtime_jst(totime);
  if (start_unixtime < 0 || end_unixtime <= start_unixtime) return std::nullopt;

  RadikoStreamPlan plan;
  plan.area_id = auth_state.area_id;
  plan.request_headers = "X-Radiko-Authtoken: " + auth_state.authtoken + "\r\n"
      + "X-Radiko-AreaId: " + auth_state.area_id + "\r\n";

  const std::string lsid = generate_lsid();
  for (const auto& base_url : playlist_urls) {
    log_info("Timefree playlist source: " + url_origin(base_url));
    RadikoStreamSource source;
    std::int64_t seek_timestamp = start_unixtime;
    int remaining_seconds = static_cast<int>(end_unixtime - start_unixtime);
    while (remaining_seconds > 0) {
      const int chunk_length = compute_chunk_length(remaining_seconds);
      const std::string seek = from_unixtime_jst(seek_timestamp);
      const std::string end_at = from_unixtime_jst(seek_timestamp + chunk_length);
      if (seek.empty() || end_at.empty()) return std::nullopt;

      std::ostringstream url;
      url << base_url
          << "?station_id=" << station_id
          << "&start_at=" << fromtime
          << "&ft=" << fromtime
          << "&seek=" << seek
          << "&end_at=" << end_at
          << "&to=" << end_at
          << "&l=" << chunk_length
          << "&lsid=" << lsid
          << "&type=c";
      source.chunks.push_back({url.str(), seek, chunk_length});
      seek_timestamp += chunk_length;
      remaining_seconds -= chunk_length;
    }
    plan.sources.push_back(std::move(source));
  }

  return plan;
}

}  // namespace radicc
