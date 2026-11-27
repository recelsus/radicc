#include "cli/arguments.h"
#include <cstdlib>
#include <exception>
#include <iostream>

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
        << "      -1w, -2w, -3w, -4w  Select weeks before the latest completed episode\n"
        << "                             (with -t or -i only)\n"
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
        << "      --json                Print a JSON array on stdout\n"
        << "  -h, --help                Show this help\n"
        << "\nWithout --date, adjacent dates are tried if today's schedule is empty.\n"
        << "\nExamples:\n"
        << "  " << program_name << " list --station-id JORF\n"
        << "  " << program_name << " list --station-id JORF --date 20260322 --json\n";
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
  for (int i = start_index; i < argc; ++i) {
    std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      show_usage(program_name, command);
      std::exit(0);
    } else if ((arg == "--target" || arg == "-t") && i + 1 < argc) {
      options.target = argv[++i];
    } else if ((arg == "--url" || arg == "-u") && i + 1 < argc) {
      options.url = argv[++i];
    } else if (arg == "--station-id" && i + 1 < argc) {
      options.station_id = argv[++i];
    } else if (arg == "--date" && i + 1 < argc) {
      options.date = argv[++i];
    } else if ((arg == "--id" || arg == "-i") && i + 1 < argc) {
      options.id = argv[++i];
    } else if (arg == "--date-offset" && i + 1 < argc) {
      try {
        options.date_offset = std::stoi(argv[++i]);
        options.date_offset_set = true;
      } catch (const std::exception&) {
        std::cerr << "Invalid date offset: " << argv[i] << std::endl;
        std::exit(1);
      }
      if (options.date_offset < 0) {
        std::cerr << "Date offset must be 0 or greater." << std::endl;
        std::exit(1);
      }
    } else if ((arg == "--output" || arg == "-o") && i + 1 < argc) {
      options.output = argv[++i];
    } else if ((arg == "--filename" || arg == "-f") && i + 1 < argc) {
      options.filename = argv[++i];
    } else if (arg == "-1w" || arg == "-2w" || arg == "-3w" || arg == "-4w") {
      if (command == "list" || options.weeks_back != 0) {
        std::cerr << "Only one week offset can be used with rec or fetch." << std::endl;
        std::exit(1);
      }
      options.weeks_back = arg[1] - '0';
    } else if (arg == "--json") {
      options.json_output = true;
    } else {
      std::cerr << "Invalid argument: " << arg << std::endl;
      std::cerr << "Try --help for usage." << std::endl;
      std::exit(1);
    }
  }
  if (options.weeks_back != 0 && !options.url.empty()) {
    std::cerr << "Week offsets require -t or -i, not --url." << std::endl;
    std::exit(1);
  }
}

} // namespace radicc
