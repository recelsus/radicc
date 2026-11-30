#include "cli/arguments.h"
#include "cli/command_options.h"
#include "cli/list_command.h"
#include "cli/record_command.h"
#include "cli/schedule_command.h"
#include "version.h"

#include <radicc/cancellation.h>
#include <radicc/error.h>

extern "C" {
#include <libavutil/log.h>
}

#include <csignal>
#include <exception>
#include <iostream>
#include <string>

namespace {

volatile std::sig_atomic_t g_received_signal = 0;

// First signal: request cancellation so that the running operation unwinds normally
// (temporary recordings are removed and a Radiko login is logged out). A second signal
// stops waiting: remove partial recordings and terminate immediately.
extern "C" void handle_termination_signal(int signal_number) {
  if (g_received_signal != 0) {
    radicc::remove_pending_recordings();
    std::signal(signal_number, SIG_DFL);
    std::raise(signal_number);
    return;
  }
  g_received_signal = signal_number;
  radicc::request_cancellation();
}

void install_signal_handlers() {
  for (const int signal_number : {SIGINT, SIGTERM, SIGHUP}) {
    std::signal(signal_number, handle_termination_signal);
  }
}

// After clean-up, a received signal still terminates the process by that signal so
// that callers see the conventional status (e.g. 130 for SIGINT).
int finish(int exit_code) {
  const int signal_number = g_received_signal;
  if (signal_number != 0) {
    std::signal(signal_number, SIG_DFL);
    std::raise(signal_number);
  }
  return exit_code;
}

int print_missing_subcommand(const std::string& program_name) {
  std::cerr << "Subcommand is required. Use one of: rec, fetch, list, schedule.\n";
  std::cerr << "Examples:\n";
  std::cerr << "  " << program_name << " rec --url 'https://radiko.jp/#!/ts/JORF/20260322003000'\n";
  std::cerr << "  " << program_name << " fetch -i karin-zatsudan\n";
  std::cerr << "  " << program_name << " list\n";
  std::cerr << "  " << program_name << " schedule --station-id JORF\n";
  std::cerr << "Run `" << program_name << " --help` for more information.\n";
  return 1;
}

}  // namespace

int main(int argc, char* argv[]) {
  using namespace radicc;
  install_signal_handlers();
  // The library does not change FFmpeg's process-wide log level; the CLI hides its
  // per-segment info messages and keeps errors.
  av_log_set_level(AV_LOG_ERROR);
  try {
    const std::string program_name = argc > 0 ? std::string(argv[0]) : std::string("radicc");
    if (argc < 2) return print_missing_subcommand(program_name);

    const std::string command = argv[1];
    if (command == "--help" || command == "-h") {
      show_usage(program_name);
      return 0;
    }
    if (command == "--version" || command == "-v") {
      std::cout << "radicc " << RADICC_VERSION << " (" << RADICC_GIT_REV << ")\n";
      return 0;
    }
    if (command != "rec" && command != "fetch" && command != "list" && command != "schedule") {
      std::cerr << "Error: unknown command '" << command << "'.\n";
      std::cerr << "Try --help for usage.\n";
      return 1;
    }

    CommandOptions options;
    options.fetch_only = command == "fetch";
    parse_arguments(program_name, command, argc, argv, 2, options);

    if (command == "list") return finish(run_list_command(options));
    if (command == "schedule") return finish(run_schedule_command(options));
    return finish(run_record_command(options));
  } catch (const RadiccError& error) {
    std::cerr << "Error: " << error.what() << std::endl;
    return finish(1);
  } catch (const std::exception& error) {
    std::cerr << "Unexpected error: " << error.what() << std::endl;
    return finish(1);
  }
}
