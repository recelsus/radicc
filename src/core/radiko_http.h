#pragma once

#include <optional>
#include <string>
#include <vector>

namespace radicc {

// Runs a command and captures its stdout; stderr is discarded so that diagnostics can
// never mix into the captured body. `input` is written to the child's stdin, which is
// then closed; it must be small (well under a pipe buffer).
// A cancellable command is terminated by request_cancellation() and then throws
// RadiccError("Interrupted."); clean-up commands such as logout pass false.
int run_command_capture(
    const std::vector<std::string>& args,
    std::string& output,
    const std::string& input = std::string(),
    bool cancellable = true);
std::optional<std::string> curl_text(
    const std::vector<std::string>& args,
    const std::string& input = std::string());

// One line of a curl config file (`curl --config -`), with the value quoted and escaped.
// Secrets such as passwords and session IDs are passed this way through stdin so that
// they never appear in the process list.
std::string curl_config_option(const std::string& name, const std::string& value);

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

// Removes the trailing "\nRADICC_HTTP_STATUS:NNN\n" written by curl_get's --write-out
// from `output` and returns NNN, or 0 when it is absent or malformed. The marker is
// always removed when present, so `output` is left with only the response body.
int extract_http_status(std::string& output);

// GET with timeouts. A parsed HTTP status of 400 or above is an error even when
// curl --fail returns 0; otherwise exit code 0 is success if the status is missing.
// Transient failures (timeouts, 408, 429, 5xx) are retried by curl.
HttpFetchResult curl_get(const std::string& url);
// curl_get that collapses every failure to nullopt.
std::optional<std::string> curl_get_text(const std::string& url);
std::string trim_crlf(std::string value);

}  // namespace radicc
