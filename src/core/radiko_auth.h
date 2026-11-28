#pragma once

#include <optional>
#include <string>

namespace radicc {

struct RadikoLoginSession {
  std::string session_id;
  bool is_areafree = false;
  std::optional<bool> has_timefree30;
};

struct RadikoAuthState {
  std::string authtoken;
  std::string area_id;
};

std::optional<RadikoLoginSession> login_to_radiko(const std::string& mail, const std::string& password);
std::optional<bool> parse_timefree30_entitlement(const std::string& body);
std::optional<bool> parse_timefree30_check_response(const std::string& body);
std::optional<RadikoLoginSession> parse_radiko_login_response(const std::string& body);
std::optional<RadikoAuthState> authorize_radiko(const std::string& session_id);
std::optional<bool> is_station_available_in_area(
    const std::string& station_id,
    const std::string& area_id);
void logout_from_radiko(const std::string& radiko_session);

}  // namespace radicc
