#pragma once

#include <string>

namespace radicc {

// Upper bound of the schedule command's -N day offset.
constexpr int kMaxScheduleDaysBack = 30;

struct CommandOptions {
  std::string target;
  std::string id;
  std::string url;
  std::string station_id;
  std::string date;
  std::string output;
  std::string filename;
  bool json_output = false;
  bool fetch_only = false;
  bool date_offset_set = false;
  int date_offset = 0;
  int schedule_days_back = 0;
  int previous_broadcasts = 0;
};

}  // namespace radicc
