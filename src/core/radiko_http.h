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
std::optional<std::string> curl_get_text(const std::string& url);
std::string trim_crlf(std::string value);

}  // namespace radicc
