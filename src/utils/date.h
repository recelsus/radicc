#pragma once
#include <cstdint>
#include <string>

namespace radicc {

// All datetimes are Radiko schedule strings in JST: YYYYMMDD or YYYYMMDDHHMMSS.
// Conversions are pure arithmetic and do not depend on the process time zone.
bool is_valid_date8(const std::string& value);
bool is_valid_datetime14(const std::string& value);
std::int64_t to_unixtime_jst(const std::string& datetime14);
std::string from_unixtime_jst(std::int64_t unixtime);
std::string shift_date8(const std::string& yyyymmdd, int days);
int minutes_between(const std::string& from14, const std::string& to14);
std::string current_yyyymmdd_jst();
std::string time_hhmm(const std::string& datetime14);

} // namespace radicc
