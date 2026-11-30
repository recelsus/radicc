#include "cli/list_command.h"

#include "cli/program_config.h"
#include "core/radiko_programs_xml.h"
#include "utils/date.h"
#include "utils/text.h"

#include <algorithm>
#include <array>
#include <clocale>
#include <cstdint>
#include <cwchar>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string_view>
#include <tuple>
#include <utility>

namespace radicc {
namespace {

constexpr std::int64_t kDaySeconds = 86400;
constexpr std::int64_t kJstOffsetSeconds = 9 * 3600;
constexpr std::array<const char*, 7> kWeekdays = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};

struct ConfiguredProgrammeRow {
  ProgramConfig config;
  std::vector<BroadcastSlot> slots;
  bool schedule_available = false;
};

std::vector<ConfiguredProgrammeRow> load_rows() {
  auto configs = load_program_configs(get_program_config_directory());
  std::sort(configs.begin(), configs.end(), [](const auto& left, const auto& right) {
    return std::tie(left.station, left.name, left.id)
        < std::tie(right.station, right.name, right.id);
  });

  std::map<std::string, ScheduleFetchResult> schedules;
  for (const auto& config : configs) {
    if (schedules.find(config.station) == schedules.end()) {
      schedules.emplace(config.station, fetch_weekly_programs(config.station));
    }
  }

  std::vector<ConfiguredProgrammeRow> rows;
  rows.reserve(configs.size());
  for (auto& config : configs) {
    const auto& schedule = schedules.at(config.station);
    ConfiguredProgrammeRow row;
    row.schedule_available = schedule.ok();
    if (row.schedule_available) row.slots = weekly_broadcast_slots(config, schedule.programs);
    row.config = std::move(config);
    rows.push_back(std::move(row));
  }
  return rows;
}

std::string slot_text(const ConfiguredProgrammeRow& row) {
  if (!row.schedule_available) return "schedule unavailable";
  if (row.slots.empty()) return {};
  std::string result;
  for (const auto& slot : row.slots) {
    if (!result.empty()) result += ", ";
    result += slot.weekday + " " + slot.time;
  }
  return result;
}

std::size_t next_character_width(std::string_view value, std::size_t position, std::size_t& length) {
  std::mbstate_t state{};
  wchar_t character = 0;
  length = std::mbrtowc(&character, value.data() + position, value.size() - position, &state);
  if (length == static_cast<std::size_t>(-1) || length == static_cast<std::size_t>(-2) || length == 0) {
    length = 1;
    return 1;
  }
  const int cells = ::wcwidth(character);
  return cells < 0 ? 1 : static_cast<std::size_t>(cells);
}

std::size_t display_width(std::string_view value) {
  std::size_t width = 0;
  for (std::size_t position = 0; position < value.size();) {
    std::size_t length = 0;
    width += next_character_width(value, position, length);
    position += length;
  }
  return width;
}

std::vector<std::string> wrap_column(std::string_view value, std::size_t width) {
  std::vector<std::string> lines;
  std::string line;
  std::size_t line_width = 0;
  for (std::size_t position = 0; position < value.size();) {
    std::size_t length = 0;
    const std::size_t cells = next_character_width(value, position, length);
    if (!line.empty() && line_width + cells > width) {
      lines.push_back(std::move(line));
      line.clear();
      line_width = 0;
    }
    line.append(value.substr(position, length));
    line_width += cells;
    position += length;
  }
  lines.push_back(std::move(line));
  return lines;
}

std::string truncate_column(std::string_view value, std::size_t width) {
  if (display_width(value) <= width) return std::string(value);
  constexpr std::string_view suffix = "...";
  if (width <= suffix.size()) return std::string(width, '.');
  const std::size_t content_width = width - suffix.size();
  std::string result;
  std::size_t used_width = 0;
  for (std::size_t position = 0; position < value.size();) {
    std::size_t length = 0;
    const std::size_t cells = next_character_width(value, position, length);
    if (used_width + cells > content_width) break;
    result.append(value.substr(position, length));
    used_width += cells;
    position += length;
  }
  result += suffix;
  return result;
}

void print_cell(const std::string& value, std::size_t width) {
  std::cout << value << std::string(width - std::min(width, display_width(value)), ' ');
}

}  // namespace

std::vector<BroadcastSlot> weekly_broadcast_slots(
    const ProgramConfig& config,
    const std::vector<ProgramEventInfo>& programs) {
  std::set<std::pair<int, std::string>> unique_slots;
  const std::string title = decode_xml_entities(config.name);
  for (const auto& program : programs) {
    if (program.title != title || !is_valid_datetime14(program.ft)) continue;
    const std::int64_t start = to_unixtime_jst(program.ft);
    if (start < 0) continue;
    std::int64_t broadcast_day = (start + kJstOffsetSeconds) / kDaySeconds;
    int hour = (program.ft[8] - '0') * 10 + program.ft[9] - '0';
    std::string broadcast_time = time_hhmm(program.ft);
    if (hour < 5) {
      --broadcast_day;
      hour += 24;
      broadcast_time = std::to_string(hour) + ":" + program.ft.substr(10, 2);
    }
    const int weekday = static_cast<int>((broadcast_day + 3) % 7);
    unique_slots.emplace(weekday, broadcast_time);
  }

  std::vector<BroadcastSlot> slots;
  slots.reserve(unique_slots.size());
  for (const auto& [weekday, time] : unique_slots) {
    slots.push_back({kWeekdays[static_cast<std::size_t>(weekday)], time});
  }
  return slots;
}

int run_list_command(const CommandOptions& options) {
  const auto rows = load_rows();
  if (options.json_output) {
    std::ostringstream json;
    json << '[';
    for (std::size_t i = 0; i < rows.size(); ++i) {
      const auto& row = rows[i];
      if (i > 0) json << ',';
      json << "{\"name\":\"" << json_escape(row.config.name) << "\","
           << "\"id\":\"" << json_escape(row.config.id) << "\","
           << "\"station\":\"" << json_escape(row.config.station) << "\","
           << "\"schedule_available\":" << (row.schedule_available ? "true" : "false") << ','
           << "\"broadcasts\":[";
      for (std::size_t j = 0; j < row.slots.size(); ++j) {
        if (j > 0) json << ',';
        json << "{\"weekday\":\"" << row.slots[j].weekday << "\","
             << "\"time\":\"" << row.slots[j].time << "\"}";
      }
      json << "]}";
    }
    json << ']';
    std::cout << json.str() << '\n';
    return 0;
  }

  std::setlocale(LC_CTYPE, "");
  std::size_t station_width = 7;
  std::size_t name_width = 4;
  std::size_t time_width = 10;
  std::size_t id_width = 2;
  for (const auto& row : rows) {
    station_width = std::max(station_width, display_width(row.config.station));
    name_width = std::max(name_width, std::min(std::size_t{48}, display_width(row.config.name)));
    time_width = std::max(time_width, std::min(std::size_t{34}, display_width(slot_text(row))));
    id_width = std::max(id_width, std::min(std::size_t{34}, display_width(row.config.id)));
  }

  print_cell("Station", station_width);
  std::cout << "  ";
  print_cell("Name", name_width);
  std::cout << "  ";
  print_cell("Time (JST)", time_width);
  std::cout << "  ID\n";
  std::cout << std::string(station_width + name_width + time_width + id_width + 6, '-') << '\n';
  for (const auto& row : rows) {
    const auto station_lines = wrap_column(row.config.station, station_width);
    const std::vector<std::string> name_lines = {truncate_column(row.config.name, name_width)};
    const auto time_lines = wrap_column(slot_text(row), time_width);
    const auto id_lines = wrap_column(row.config.id.empty() ? "-" : row.config.id, id_width);
    const std::size_t lines = std::max({station_lines.size(), name_lines.size(),
        time_lines.size(), id_lines.size()});
    for (std::size_t line = 0; line < lines; ++line) {
      print_cell(line < station_lines.size() ? station_lines[line] : "", station_width);
      std::cout << "  ";
      print_cell(line < name_lines.size() ? name_lines[line] : "", name_width);
      std::cout << "  ";
      print_cell(line < time_lines.size() ? time_lines[line] : "", time_width);
      std::cout << "  ";
      std::cout << (line < id_lines.size() ? id_lines[line] : "") << '\n';
    }
  }
  return 0;
}

}  // namespace radicc
