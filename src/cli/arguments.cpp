#include "cli/arguments.h"

#include "core/radiko_programs.h"
#include "utils/error.h"

#include <radicc/record.h>

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <system_error>

namespace radicc {

void show_usage(const std::string& program_name, const std::string& command) {
  if (command == "rec" || command == "fetch") {
    const bool is_record = command == "rec";
    std::cout
        << "Usage: " << program_name << " " << command
        << " (-t <name> | -i <id> | -u <url>) [options]\n\n"
        << (is_record ? "Record a completed Radiko broadcast as an m4a file.\n"
                      : "Resolve a completed broadcast and output path without recording.\n")
        << "\nProgramme selection:\n"
        << "  -t, --target <name>       Select by the name in a programme .conf file\n"
        << "  -i, --id <id>             Select by the id in a programme .conf file\n"
        << "  -u, --url <url>           Use a Radiko timeshift URL; no .conf is read\n"
        << "      -N                    With --url, select the Nth (1-30) previous broadcast\n"
        << "                            with the same title\n"
        << "      -Nd                   With -t or -i, select N days (1-30) before the\n"
        << "                            latest completed episode\n"
        << "      -Nw                   With -t or -i, select N weeks (1-4) before the\n"
        << "                            latest completed episode\n"
        << "\nOutput:\n"
        << "  -o, --output <dir>        Output directory; overrides RADICC_DIR\n"
        << "  -f, --filename <name>    Set filename; .m4a is added if omitted\n"
        << "                             (a path or another extension is rejected)\n"
        << "      --date-offset <days>  Move the generated filename date back by days\n"
        << "                             (does not change the broadcast or -f)\n"
        << "      --json                Print the result as JSON on stdout\n"
        << "  -h, --help                Show this help\n"
        << "\nProgramme files:\n"
        << "  Place *.conf in $XDG_CONFIG_HOME/radicc/, or ~/.config/radicc/\n"
        << "  when XDG_CONFIG_HOME is unset. Required keys: name, station.\n"
        << "  Optional keys: id, dir, date_offset, pfm, img.\n"
        << "  A non-empty pfm or img overrides the value in the schedule.\n"
        << "  Recording duration comes from the schedule.\n"
        << "\nEnvironment:\n"
        << "  RADIKO_USER and RADIKO_PASS are optional login credentials.\n"
        << "  RADICC_DIR sets the default output directory (otherwise ./).\n"
        << "  The application does not read env or .env files.\n"
        << "\nExamples:\n"
        << "  " << program_name << " " << command << " -i my-program\n"
        << "  " << program_name << " " << command << " -i my-program -1d\n"
        << "  " << program_name << " " << command
        << " -u 'https://radiko.jp/#!/ts/JORF/20260322003000' -2\n"
        << "  " << program_name << " " << command << " -t 'Program Title' -1w\n"
        << "  " << program_name << " " << command
        << " -u 'https://radiko.jp/#!/ts/JORF/20260322003000'"
        << " -o ./recordings -f episode.m4a\n";
    return;
  }

  if (command == "list") {
    std::cout
        << "Usage: " << program_name << " list --station-id <id> [options]\n\n"
        << "Show a station's schedule and timeshift URLs.\n"
        << "\nOptions:\n"
        << "      --station-id <id>     Radiko station ID (required)\n"
        << "      --date <YYYYMMDD>     Schedule date in JST (default: today)\n"
        << "      -Nd                   List N days (1-30) before --date or today (JST)\n"
        << "      -Nw                   List N weeks (1-4) before --date or today (JST)\n"
        << "      --json                Print a JSON array on stdout\n"
        << "  -h, --help                Show this help\n"
        << "\nRelative offsets use --date as their base, or today when --date is absent.\n"
        << "Without either, adjacent dates are tried if today is empty.\n"
        << "\nExamples:\n"
        << "  " << program_name << " list --station-id JORF\n"
        << "  " << program_name << " list --station-id JORF --date 20260322 -1w --json\n";
    return;
  }

  std::cout
      << "Usage: " << program_name << " <command> [options]\n\n"
      << "Record completed Radiko broadcasts or inspect programme schedules.\n"
      << "\nCommands:\n"
      << "  rec      Record a broadcast as an m4a file\n"
      << "  fetch    Resolve programme details without recording\n"
      << "  list     Show a station's schedule and timeshift URLs\n"
      << "\nTop-level options:\n"
      << "  -h, --help     Show this help\n"
      << "  -v, --version  Show the version\n"
      << "\n"
      << "Examples:\n"
      << "  " << program_name << " rec -i my-program\n"
      << "  " << program_name << " fetch -t 'Program Title' -1w --json\n"
      << "  " << program_name << " list --station-id JORF --date 20260322\n"
      << "\n"
      << "Run `" << program_name << " <command> --help` for detailed options.\n";
}

void parse_arguments(
    const std::string& program_name,
    const std::string& command,
    int argc,
    char* argv[],
    int start_index,
    CommandOptions& options) {
  const bool is_list = command == "list";
  for (int i = start_index; i < argc; ++i) {
    const std::string arg = argv[i];
    const auto next_value = [&]() -> std::string {
      if (i + 1 >= argc) fail("Option " + arg + " requires a value.");
      return argv[++i];
    };
    const auto require_command = [&](bool allowed) {
      if (!allowed) fail("Option " + arg + " cannot be used with " + command + ". Try --help for usage.");
    };

    if (arg == "--help" || arg == "-h") {
      show_usage(program_name, command);
      std::exit(0);
    } else if (arg == "--json") {
      options.json_output = true;
    } else if (arg == "--station-id") {
      require_command(is_list);
      options.station_id = next_value();
    } else if (arg == "--date") {
      require_command(is_list);
      options.date = next_value();
    } else if (arg == "--target" || arg == "-t") {
      require_command(!is_list);
      options.target = next_value();
    } else if (arg == "--id" || arg == "-i") {
      require_command(!is_list);
      options.id = next_value();
    } else if (arg == "--url" || arg == "-u") {
      require_command(!is_list);
      options.url = next_value();
    } else if (arg == "--output" || arg == "-o") {
      require_command(!is_list);
      options.output = next_value();
    } else if (arg == "--filename" || arg == "-f") {
      require_command(!is_list);
      options.filename = next_value();
    } else if (arg == "--date-offset") {
      require_command(!is_list);
      const std::string value = next_value();
      int offset = 0;
      const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), offset);
      if (error != std::errc{} || end != value.data() + value.size() || offset < 0) {
        fail("Date offset must be an integer of 0 or greater: " + value);
      }
      options.date_offset = offset;
      options.date_offset_set = true;
    } else if (arg.size() >= 3 && arg[0] == '-' && std::isdigit(static_cast<unsigned char>(arg[1]))
        && (arg.back() == 'd' || arg.back() == 'w')) {
      const std::string value = arg.substr(1, arg.size() - 2);
      int amount = 0;
      const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), amount);
      const int maximum = arg.back() == 'd' ? kMaxDaysBack : kMaxWeeksBack;
      if (error != std::errc{} || end != value.data() + value.size()
          || amount < 1 || amount > maximum) {
        fail("Relative offset must be -1d through -" + std::to_string(kMaxDaysBack)
            + "d or -1w through -" + std::to_string(kMaxWeeksBack) + "w: " + arg);
      }
      if (options.previous_broadcasts != 0 || options.days_back != 0 || options.weeks_back != 0) {
        fail("Only one relative offset can be used.");
      }
      if (arg.back() == 'd') options.days_back = amount;
      else options.weeks_back = amount;
    } else if (arg.size() >= 2 && arg.front() == '-'
        && std::all_of(arg.begin() + 1, arg.end(), [](unsigned char c) { return std::isdigit(c); })) {
      require_command(!is_list);
      int amount = 0;
      const auto [end, error] = std::from_chars(arg.data() + 1, arg.data() + arg.size(), amount);
      if (error != std::errc{} || end != arg.data() + arg.size()
          || amount < 1 || amount > kMaxPreviousBroadcasts) {
        fail("Previous broadcast count must be -1 through -"
            + std::to_string(kMaxPreviousBroadcasts) + ": " + arg);
      }
      if (options.previous_broadcasts != 0 || options.days_back != 0 || options.weeks_back != 0) {
        fail("Only one relative offset can be used.");
      }
      options.previous_broadcasts = amount;
    } else {
      fail("Invalid argument: " + arg + ". Try --help for usage.");
    }
  }
}

} // namespace radicc
