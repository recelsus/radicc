#pragma once
#include <optional>
#include <string>

namespace radicc {

struct RadikoCredentials {
  std::string user;
  std::string pass;
};

// $XDG_CONFIG_HOME/radicc, or ~/.config/radicc. Throws RadiccError if neither is available.
std::string get_config_directory();
// RADIKO_USER and RADIKO_PASS, when both are set and non-empty.
std::optional<RadikoCredentials> read_radiko_credentials();
// RADICC_DIR with a leading ~ expanded, or "./" when unset.
std::string default_output_directory();

} // namespace radicc
