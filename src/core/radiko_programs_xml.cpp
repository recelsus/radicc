#include "core/radiko_programs_xml.h"

#include "core/radiko_http.h"
#include "utils/date.h"
#include "utils/text.h"

#include <cctype>
#include <optional>
#include <regex>
#include <unordered_map>
#include <utility>

namespace radicc {
namespace {

std::optional<std::string> find_attribute(
    const std::string& open_tag,
    const std::string& name) {
  const std::string needle = name + "=\"";
  std::size_t position = 0;
  while ((position = open_tag.find(needle, position)) != std::string::npos) {
    if (position == 0 || std::isspace(static_cast<unsigned char>(open_tag[position - 1]))) {
      const std::size_t value_start = position + needle.size();
      const std::size_t value_end = open_tag.find('"', value_start);
      if (value_end != std::string::npos) {
        return decode_xml_entities(open_tag.substr(value_start, value_end - value_start));
      }
      return std::nullopt;
    }
    position += needle.size();
  }
  return std::nullopt;
}

std::string find_element_text(const std::string& body, const std::string& name) {
  const std::string open_tag = "<" + name + ">";
  const std::string close_tag = "</" + name + ">";
  const std::size_t value_start = body.find(open_tag);
  if (value_start == std::string::npos) return {};
  const std::size_t content_start = value_start + open_tag.size();
  const std::size_t value_end = body.find(close_tag, content_start);
  if (value_end == std::string::npos) return {};
  return decode_xml_entities(body.substr(content_start, value_end - content_start));
}

ScheduleFetcher& schedule_fetcher() {
  static ScheduleFetcher fetcher;
  return fetcher;
}

ScheduleFetchResult fetch_programs(const std::string& url) {
  if (schedule_fetcher()) return schedule_fetcher()(url);
  const auto response = curl_get(url);
  ScheduleFetchResult result;
  switch (response.status) {
    case HttpFetchStatus::ok:
      result.status = ScheduleFetchStatus::ok;
      result.programs = parse_programs_from_xml(response.body);
      break;
    case HttpFetchStatus::http_error:
      result.status = response.http_status >= 400 && response.http_status < 500
          && response.http_status != 408 && response.http_status != 429
          ? ScheduleFetchStatus::rejected : ScheduleFetchStatus::http_error;
      break;
    case HttpFetchStatus::network_error:
      result.status = ScheduleFetchStatus::unreachable;
      break;
  }
  return result;
}

}  // namespace

std::vector<ProgramEventInfo> parse_programs_from_xml(const std::string& xml) {
  std::vector<ProgramEventInfo> programs;
  std::size_t position = 0;
  while ((position = xml.find("<prog ", position)) != std::string::npos) {
    const std::size_t open_end = xml.find('>', position);
    if (open_end == std::string::npos) break;
    const std::size_t close_start = xml.find("</prog>", open_end + 1);
    if (close_start == std::string::npos) break;

    const std::string open_tag = xml.substr(position, open_end - position + 1);
    const auto id = find_attribute(open_tag, "id");
    const auto ft = find_attribute(open_tag, "ft");
    const auto to = find_attribute(open_tag, "to");
    if (!id || !ft || !to || ft->size() != 14 || to->size() != 14) {
      position = close_start + 7;
      continue;
    }

    const std::string body = xml.substr(open_end + 1, close_start - open_end - 1);
    ProgramEventInfo info;
    info.event_id = *id;
    info.event_url = std::string("https://radiko.jp/mobile/events/") + *id;
    info.ft = *ft;
    info.to = *to;
    info.title = find_element_text(body, "title");
    info.pfm = find_element_text(body, "pfm");
    info.image_url = find_element_text(body, "img");
    programs.push_back(std::move(info));
    position = close_start + 7;
  }
  return programs;
}

ScheduleFetchResult fetch_daily_programs(const std::string& station_id, const std::string& yyyymmdd) {
  if (station_id.empty() || !is_valid_date8(yyyymmdd)) return {};
  return fetch_programs("https://radiko.jp/v3/program/station/date/" + yyyymmdd + "/" + station_id + ".xml");
}

ScheduleFetchResult fetch_weekly_programs(const std::string& station_id) {
  if (station_id.empty()) return {};
  return fetch_programs("https://radiko.jp/v3/program/station/weekly/" + station_id + ".xml");
}

void set_schedule_fetcher_for_testing(ScheduleFetcher fetcher) {
  schedule_fetcher() = std::move(fetcher);
}

void merge_programs(std::vector<ProgramEventInfo>& programs, std::vector<ProgramEventInfo> incoming) {
  std::unordered_map<std::string, std::size_t> index;
  for (std::size_t i = 0; i < programs.size(); ++i) index.emplace(programs[i].event_id + "|" + programs[i].ft, i);
  for (auto& program : incoming) {
    const auto [position, inserted] = index.emplace(program.event_id + "|" + program.ft, programs.size());
    if (inserted) {
      programs.push_back(std::move(program));
      continue;
    }
    ProgramEventInfo& kept = programs[position->second];
    if (kept.to.empty()) kept.to = program.to;
    if (kept.title.empty()) kept.title = program.title;
    if (kept.pfm.empty()) kept.pfm = program.pfm;
    if (kept.image_url.empty()) kept.image_url = program.image_url;
  }
}

void fill_program_image_from_event_page(ProgramEventInfo& info) {
  if (!info.image_url.empty() || info.event_url.empty()) return;
  const auto html = curl_get_text(info.event_url);
  if (!html) return;
  static const std::regex img_re(R"(<img[^>]+src=\"([^\"]+)\")");
  std::smatch m;
  if (std::regex_search(*html, m, img_re)) info.image_url = m[1].str();
}

}  // namespace radicc
