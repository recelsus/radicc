#include "core/radiko_http.h"

#include <cerrno>
#include <string_view>
#include <utility>

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace radicc {
namespace {

int extract_http_status(std::string& output) {
  constexpr std::string_view marker = "\nRADICC_HTTP_STATUS:";
  const std::size_t position = output.rfind(marker);
  if (position == std::string::npos || output.size() != position + marker.size() + 4
      || output.back() != '\n') return 0;

  int status = 0;
  for (std::size_t index = position + marker.size(); index < position + marker.size() + 3; ++index) {
    if (output[index] < '0' || output[index] > '9') return 0;
    status = status * 10 + (output[index] - '0');
  }
  output.erase(position);
  return status;
}

void close_pipe(int fds[2]) {
  close(fds[0]);
  close(fds[1]);
}

// Close-on-exec pipes stop concurrently spawned commands from inheriting each
// other's pipe ends (which would delay EOF). dup2 in the child clears the flag.
int make_pipe(int fds[2]) {
#if defined(__linux__)
  return pipe2(fds, O_CLOEXEC);
#else
  if (pipe(fds) != 0) return -1;
  for (int i = 0; i < 2; ++i) {
    if (fcntl(fds[i], F_SETFD, FD_CLOEXEC) != 0) {
      close_pipe(fds);
      return -1;
    }
  }
  return 0;
#endif
}

}  // namespace

int run_command_capture(
    const std::vector<std::string>& args,
    std::string& output,
    const std::string& input) {
  int out_pipe[2];
  int in_pipe[2];
  if (make_pipe(out_pipe) != 0) return -1;
  if (make_pipe(in_pipe) != 0) {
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
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) break;
    written += static_cast<std::size_t>(n);
  }
  close_pipe(in_pipe);
  close(out_pipe[1]);

  char buf[4096];
  for (;;) {
    const ssize_t n = read(out_pipe[0], buf, sizeof(buf));
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) break;
    output.append(buf, static_cast<size_t>(n));
  }
  close(out_pipe[0]);

  int status = 0;
  pid_t waited = 0;
  do {
    waited = waitpid(pid, &status, 0);
  } while (waited < 0 && errno == EINTR);
  if (waited < 0) return -1;
  if (WIFEXITED(status)) return WEXITSTATUS(status);
  return -1;
}

std::optional<std::string> curl_text(const std::vector<std::string>& args, const std::string& input) {
  std::string result;
  if (run_command_capture(args, result, input) != 0) return std::nullopt;
  return result;
}

HttpFetchResult curl_get(const std::string& url) {
  constexpr int kCurlHttpError = 22;  // --fail and an HTTP status >= 400
  HttpFetchResult result;
  std::string output;
  const int rc = run_command_capture({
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
      "--write-out", "\nRADICC_HTTP_STATUS:%{http_code}\n",
      url,
  }, output);
  result.http_status = extract_http_status(output);
  if (rc == 0) {
    if (result.http_status >= 200 && result.http_status < 400) {
      result.status = HttpFetchStatus::ok;
      result.body = std::move(output);
    }
  } else {
    result.status = rc == kCurlHttpError ? HttpFetchStatus::http_error : HttpFetchStatus::network_error;
  }
  return result;
}

std::optional<std::string> curl_get_text(const std::string& url) {
  auto result = curl_get(url);
  if (result.status != HttpFetchStatus::ok) return std::nullopt;
  return std::move(result.body);
}

std::string trim_crlf(std::string value) {
  while (!value.empty() && (value.back() == '\n' || value.back() == '\r')) {
    value.pop_back();
  }
  return value;
}

}  // namespace radicc
