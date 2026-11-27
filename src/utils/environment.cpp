#include "utils/environment.h"

#include "utils/error.h"

#include <cstdlib>

namespace radicc {
namespace {

std::string read_env(const char* name) {
  const char* value = std::getenv(name);
  return value ? std::string(value) : std::string();
}

}  // namespace

std::string get_config_directory() {
  const std::string xdg_config_home = read_env("XDG_CONFIG_HOME");
  if (!xdg_config_home.empty()) return xdg_config_home + "/radicc";
  const std::string home = read_env("HOME");
  if (!home.empty()) return home + "/.config/radicc";
  fail("Could not determine the config directory: XDG_CONFIG_HOME and HOME are unset.");
}

std::optional<RadikoCredentials> read_radiko_credentials() {
  RadikoCredentials credentials{read_env("RADIKO_USER"), read_env("RADIKO_PASS")};
  if (credentials.user.empty() || credentials.pass.empty()) return std::nullopt;
  return credentials;
}

std::string default_output_directory() {
  std::string dir = read_env("RADICC_DIR");
  if (dir.empty()) return "./";
  const std::string home = read_env("HOME");
  if (!home.empty() && dir.front() == '~' && (dir.size() == 1 || dir[1] == '/')) {
    dir.replace(0, 1, home);
  }
  return dir;
}

} // namespace radicc
