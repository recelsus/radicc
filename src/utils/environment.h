#pragma once
#include <string>

namespace radicc {

std::string get_config_directory();
bool check_radiko_credentials(std::string& radiko_user, std::string& radiko_pass, std::string& output_dir);

} // namespace radicc
