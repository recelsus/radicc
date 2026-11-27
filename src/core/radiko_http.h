#pragma once

#include <optional>
#include <string>
#include <vector>

namespace radicc {

// Runs a command and captures its stdout and stderr. `input` is written to the
// child's stdin, which is then closed; it must be small (well under a pipe buffer).
int run_command_capture(
    const std::vector<std::string>& args,
    std::string& output,
    const std::string& input = std::string());
std::optional<std::string> curl_text(
    const std::vector<std::string>& args,
    const std::string& input = std::string());

enum class HttpFetchStatus {
  ok,
  http_error,     // the server answered with HTTP 4xx/5xx (curl exit code 22)
  network_error,  // DNS, connection, timeout, or curl could not be run
};

struct HttpFetchResult {
  HttpFetchStatus status = HttpFetchStatus::network_error;
  std::string body;  // set only when status is ok
  int http_status = 0;  // final HTTP status, or 0 if no response was received
};

// GET with timeouts. Transient failures (timeouts, 408, 429, 5xx) are retried by curl;
// other HTTP errors such as 404 are reported immediately as http_error.
HttpFetchResult curl_get(const std::string& url);
// curl_get that collapses every failure to nullopt.
std::optional<std::string> curl_get_text(const std::string& url);
std::string trim_crlf(std::string value);

}  // namespace radicc
