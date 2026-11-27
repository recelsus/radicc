#include "core/radiko_http.h"

#include <sys/wait.h>
#include <unistd.h>

namespace radicc {
namespace {

void close_pipe(int fds[2]) {
  close(fds[0]);
  close(fds[1]);
}

}  // namespace

int run_command_capture(
    const std::vector<std::string>& args,
    std::string& output,
    const std::string& input) {
  int out_pipe[2];
  int in_pipe[2];
  if (pipe(out_pipe) != 0) return -1;
  if (pipe(in_pipe) != 0) {
    close_pipe(out_pipe);
    return -1;
  }

  pid_t pid = fork();
  if (pid == 0) {
    dup2(in_pipe[0], STDIN_FILENO);
    dup2(out_pipe[1], STDOUT_FILENO);
    dup2(out_pipe[1], STDERR_FILENO);
    close_pipe(in_pipe);
    close_pipe(out_pipe);

    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (const auto& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);
    execvp(argv[0], argv.data());
    _exit(127);
  }

  if (pid < 0) {
    close_pipe(in_pipe);
    close_pipe(out_pipe);
    return -1;
  }

  // Keep our copy of the read end open while writing so that a child which
  // exits early cannot raise SIGPIPE here; the small input fits in the buffer.
  for (std::size_t written = 0; written < input.size();) {
    const ssize_t n = write(in_pipe[1], input.data() + written, input.size() - written);
    if (n <= 0) break;
    written += static_cast<std::size_t>(n);
  }
  close_pipe(in_pipe);
  close(out_pipe[1]);

  char buf[4096];
  ssize_t n = 0;
  while ((n = read(out_pipe[0], buf, sizeof(buf))) > 0) {
    output.append(buf, static_cast<size_t>(n));
  }
  close(out_pipe[0]);

  int status = 0;
  if (waitpid(pid, &status, 0) < 0) return -1;
  if (WIFEXITED(status)) return WEXITSTATUS(status);
  return -1;
}

std::optional<std::string> curl_text(const std::vector<std::string>& args, const std::string& input) {
  std::string result;
  if (run_command_capture(args, result, input) != 0) return std::nullopt;
  return result;
}

std::optional<std::string> curl_get_text(const std::string& url) {
  return curl_text({
      "curl",
      "--silent",
      "--show-error",
      "--fail",
      "--location",
      "--compressed",
      "--connect-timeout", "15",
      "--max-time", "60",
      "--retry", "2",
      "--retry-delay", "1",
      "--retry-all-errors",
      url,
  });
}

std::string trim_crlf(std::string value) {
  while (!value.empty() && (value.back() == '\n' || value.back() == '\r')) {
    value.pop_back();
  }
  return value;
}

}  // namespace radicc
