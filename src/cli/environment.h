#pragma once
#include <radicc/record.h>

#include <optional>
#include <string>

namespace radicc {

// The CLI reads its configuration from the environment; the library never does.

// $XDG_CONFIG_HOME/radicc, or ~/.config/radicc. Throws RadiccError if neither is available.
std::string get_config_directory();
// RADIKO_USER and RADIKO_PASS, when both are set and non-empty.
std::optional<RadikoCredentials> read_radiko_credentials();
// RADICC_DIR with a leading ~ expanded, or "./" when unset.
std::string default_output_directory();

} // namespace radicc
