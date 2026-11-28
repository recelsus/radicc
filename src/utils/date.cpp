#include "utils/date.h"

#include <ctime>
#include <iomanip>
#include <sstream>

namespace radicc {
namespace {

constexpr std::int64_t kJstOffset = 9 * 3600;

bool is_leap_year(int year) {
  return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

int days_in_month(int year, int month) {
  static constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month == 2 && is_leap_year(year)) return 29;
  return kDays[month - 1];
}

bool all_digits(const std::string& value) {
  for (char ch : value) {
    if (ch < '0' || ch > '9') return false;
  }
  return true;
}

int field(const std::string& value, std::size_t pos, std::size_t len) {
  return std::stoi(value.substr(pos, len));
}

bool is_valid_ymd(const std::string& value) {
  const int year = field(value, 0, 4);
  const int month = field(value, 4, 2);
  const int day = field(value, 6, 2);
  return year >= 1970 && month >= 1 && month <= 12 && day >= 1 && day <= days_in_month(year, month);
}

}  // namespace

bool is_valid_date8(const std::string& value) {
  return value.size() == 8 && all_digits(value) && is_valid_ymd(value);
}

bool is_valid_datetime14(const std::string& value) {
  if (value.size() != 14 || !all_digits(value) || !is_valid_ymd(value)) return false;
  return field(value, 8, 2) <= 23 && field(value, 10, 2) <= 59 && field(value, 12, 2) <= 59;
}

std::int64_t to_unixtime_jst(const std::string& datetime14) {
  if (!is_valid_datetime14(datetime14)) return -1;

  int year = field(datetime14, 0, 4);
  int month = field(datetime14, 4, 2);
  const int day = field(datetime14, 6, 2);
  const int hour = field(datetime14, 8, 2);
  const int minute = field(datetime14, 10, 2);
  const int second = field(datetime14, 12, 2);

  if (month < 3) {
    month += 12;
    --year;
  }

  const std::int64_t days = (365LL * year) + (year / 4) - (year / 100) + (year / 400)
      + ((306LL * (month + 1)) / 10) - 428 + day - 719163;
  return days * 86400 + (hour * 3600) + (minute * 60) + second - kJstOffset;
}

std::string from_unixtime_jst(std::int64_t unixtime) {
  std::int64_t tm = unixtime + kJstOffset;
  if (tm < 0) return {};

  const int second = static_cast<int>(tm % 60);
  tm /= 60;
  const int minute = static_cast<int>(tm % 60);
  tm /= 60;
  const int hour = static_cast<int>(tm % 24);
  std::int64_t left_days = tm / 24 + 1;

  int year = 1970;
  while (left_days > (is_leap_year(year) ? 366 : 365)) {
    left_days -= is_leap_year(year) ? 366 : 365;
    ++year;
  }
  int month = 1;
  while (month <= 12 && left_days > days_in_month(year, month)) {
    left_days -= days_in_month(year, month);
    ++month;
  }

  std::ostringstream os;
  os << std::setfill('0')
     << std::setw(4) << year
     << std::setw(2) << month
     << std::setw(2) << left_days
     << std::setw(2) << hour
     << std::setw(2) << minute
     << std::setw(2) << second;
  return os.str();
}

std::string shift_date8(const std::string& yyyymmdd, int days) {
  if (!is_valid_date8(yyyymmdd)) return {};
  const std::int64_t unixtime = to_unixtime_jst(yyyymmdd + "000000");
  const std::string shifted = from_unixtime_jst(unixtime + static_cast<std::int64_t>(days) * 86400);
  return shifted.size() == 14 ? shifted.substr(0, 8) : std::string();
}

int minutes_between(const std::string& from14, const std::string& to14) {
  const std::int64_t from = to_unixtime_jst(from14);
  const std::int64_t to = to_unixtime_jst(to14);
  if (from < 0 || to <= from) return 0;
  return static_cast<int>((to - from) / 60);
}

std::string current_yyyymmdd_jst() {
  return from_unixtime_jst(static_cast<std::int64_t>(std::time(nullptr))).substr(0, 8);
}

std::string time_hhmm(const std::string& datetime14) {
  return datetime14.size() >= 12 ? datetime14.substr(8, 2) + ":" + datetime14.substr(10, 2) : std::string();
}

} // namespace radicc
