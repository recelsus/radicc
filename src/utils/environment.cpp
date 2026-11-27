#include "utils/environment.h"
#include <algorithm>
#include <cstdlib>
#include <iostream>

namespace radicc {

std::string get_config_directory() {
  const char* xdg_config_home = std::getenv("XDG_CONFIG_HOME");
  std::string config_path;
  if (xdg_config_home && *xdg_config_home) {
    config_path = std::string(xdg_config_home) + "/radicc";
  } else {
    const char* home = std::getenv("HOME");
    if (home) config_path = std::string(home) + "/.config/radicc";
    else { std::cerr << "Error: Could not determine home directory.\n"; std::exit(1); }
  }
  return config_path;
}

bool check_radiko_credentials(std::string& radiko_user, std::string& radiko_pass, std::string& output_dir) {
  const char* home = std::getenv("HOME");
  const auto expand_path = [&](const std::string& raw) -> std::string {
    std::string expanded = raw;
    expanded.erase(std::remove(expanded.begin(), expanded.end(), '\"'), expanded.end());

    if (home) {
      size_t pos = expanded.find("$HOME");
      if (pos != std::string::npos) expanded.replace(pos, 5, home);
      if (!expanded.empty() && expanded.front() == '~') {
        expanded.replace(0, 1, home);
      }
    }

    if (!expanded.empty() && expanded.back() != '/') {
      expanded += '/';
    }

    return expanded;
  };

  const char* radicc_dir = std::getenv("RADICC_DIR");
  if (radicc_dir && *radicc_dir) {
    output_dir = expand_path(radicc_dir);
  } else {
    output_dir = "./";
  }

  const char* user = std::getenv("RADIKO_USER");
  const char* pass = std::getenv("RADIKO_PASS");
  if (user && *user && pass && *pass) {
    radiko_user = user;
    radiko_pass = pass;
    return true;
  }

  radiko_user.clear();
  radiko_pass.clear();
  return false;
}

} // namespace radicc
