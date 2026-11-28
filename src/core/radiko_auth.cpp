#include "core/radiko_auth.h"

#include "core/radiko_http.h"
#include "utils/base64.h"
#include "utils/log.h"

#include <cctype>
#include <charconv>
#include <sstream>

namespace radicc {
namespace {

constexpr char kAuthKeyValue[] = "bcd151073c03b352e1ef2fd66c32209da9ca0afa";
constexpr const char* kCurlTimeouts[] = {"--connect-timeout", "15", "--max-time", "30"};

std::vector<std::string> curl_command(std::initializer_list<std::string> args) {
  std::vector<std::string> command = {"curl", "--silent"};
  command.insert(command.end(), std::begin(kCurlTimeouts), std::end(kCurlTimeouts));
  command.insert(command.end(), args);
  return command;
}

std::optional<int> parse_int(const std::string& value) {
  int result = 0;
  const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
  if (error != std::errc{} || end != value.data() + value.size()) return std::nullopt;
  return result;
}

// Position of the first character of the value for "key", or npos.
std::size_t find_json_value(const std::string& body, const std::string& key) {
  const std::string needle = "\"" + key + "\"";
  const std::size_t pos = body.find(needle);
  if (pos == std::string::npos) return std::string::npos;
  const std::size_t colon = body.find(':', pos + needle.size());
  if (colon == std::string::npos) return std::string::npos;
  return body.find_first_not_of(" \t\r\n", colon + 1);
}

std::optional<std::string> find_json_string(const std::string& body, const std::string& key) {
  const std::size_t start = find_json_value(body, key);
  if (start == std::string::npos || body[start] != '"') return std::nullopt;
  const std::size_t end = body.find('"', start + 1);
  if (end == std::string::npos) return std::nullopt;
  return body.substr(start + 1, end - start - 1);
}

bool has_success_status(const std::string& body) {
  std::size_t start = find_json_value(body, "status");
  if (start == std::string::npos) return false;
  if (body[start] == '"') ++start;
  if (body.compare(start, 3, "200") != 0) return false;
  return start + 3 >= body.size() || !std::isdigit(static_cast<unsigned char>(body[start + 3]));
}

std::optional<bool> find_json_boolish(const std::string& body, const std::string& key) {
  std::size_t start = find_json_value(body, key);
  if (start == std::string::npos) return std::nullopt;
  if (body[start] == '"') ++start;
  if (body.compare(start, 4, "true") == 0) return true;
  if (body.compare(start, 5, "false") == 0) return false;
  if (body.compare(start, 1, "1") == 0) return true;
  if (body.compare(start, 1, "0") == 0) return false;
  return std::nullopt;
}

std::optional<bool> check_timefree30_entitlement(const std::string& session_id) {
  const auto body = curl_text(curl_command({
      "--fail", "--config", "-",
      "https://radiko.jp/ap/member/webapi/v2/member/login/check"}),
      curl_config_option("cookie", "radiko_session=" + session_id));
  if (!body) return std::nullopt;
  return parse_timefree30_check_response(*body);
}

// Case-insensitive lookup of an HTTP response header; `name` must be lower case.
std::optional<std::string> extract_header_value(const std::string& headers, const std::string& name) {
  const std::string prefix = name + ":";
  std::istringstream stream(headers);
  std::string line;
  while (std::getline(stream, line)) {
    line = trim_crlf(line);
    if (line.size() < prefix.size()) continue;
    bool matches = true;
    for (std::size_t i = 0; i < prefix.size() && matches; ++i) {
      matches = std::tolower(static_cast<unsigned char>(line[i])) == prefix[i];
    }
    if (!matches) continue;
    const std::size_t value_start = line.find_first_not_of(' ', prefix.size());
    return value_start == std::string::npos ? std::string() : line.substr(value_start);
  }
  return std::nullopt;
}

}  // namespace

std::optional<bool> parse_timefree30_entitlement(const std::string& body) {
  return find_json_boolish(body, "timefreeplus");
}

std::optional<bool> parse_timefree30_check_response(const std::string& body) {
  if (!has_success_status(body)) return std::nullopt;
  return parse_timefree30_entitlement(body);
}

std::optional<RadikoLoginSession> parse_radiko_login_response(const std::string& body) {
  const auto session_id = find_json_string(body, "radiko_session");
  if (!session_id || session_id->empty()) return std::nullopt;
  RadikoLoginSession session;
  session.session_id = *session_id;
  session.is_areafree = find_json_boolish(body, "areafree").value_or(false);
  session.has_timefree30 = parse_timefree30_entitlement(body);
  return session;
}

std::optional<RadikoLoginSession> login_to_radiko(const std::string& mail, const std::string& password) {
  if (mail.empty() || password.empty()) return std::nullopt;

  // Credentials go through stdin (curl --config -) so they do not appear in the process list.
  const auto body = curl_text(curl_command({
      "--request", "POST", "--config", "-",
      "https://radiko.jp/v4/api/member/login"}),
      curl_config_option("data-urlencode", "mail=" + mail)
      + curl_config_option("data-urlencode", "pass=" + password));
  if (!body) {
    log_error("Failed to execute the Radiko login command.");
    return std::nullopt;
  }

  auto session = parse_radiko_login_response(*body);
  if (!session) {
    log_warning("Login failed: Radiko session not found.");
    return std::nullopt;
  }
  if (!session->has_timefree30) session->has_timefree30 = check_timefree30_entitlement(session->session_id);
  return session;
}

std::optional<RadikoAuthState> authorize_radiko(const std::string& session_id) {
  const auto auth1_headers = curl_text(curl_command({
      "--header", "X-Radiko-App: pc_html5",
      "--header", "X-Radiko-App-Version: 0.0.1",
      "--header", "X-Radiko-Device: pc",
      "--header", "X-Radiko-User: dummy_user",
      "--dump-header", "-",
      "--output", "/dev/null",
      "https://radiko.jp/v2/api/auth1"}));
  if (!auth1_headers) {
    log_error("Failed to execute the Radiko auth1 command.");
    return std::nullopt;
  }

  const auto authtoken = extract_header_value(*auth1_headers, "x-radiko-authtoken");
  const auto keyoffset_text = extract_header_value(*auth1_headers, "x-radiko-keyoffset");
  const auto keylength_text = extract_header_value(*auth1_headers, "x-radiko-keylength");
  const auto keyoffset = keyoffset_text ? parse_int(*keyoffset_text) : std::nullopt;
  const auto keylength = keylength_text ? parse_int(*keylength_text) : std::nullopt;
  constexpr int kAuthKeySize = sizeof(kAuthKeyValue) - 1;
  // Missing values become out of range; the comparisons cannot overflow.
  const int offset = keyoffset.value_or(-1);
  const int length = keylength.value_or(0);
  if (!authtoken || offset < 0 || length <= 0 || offset > kAuthKeySize || length > kAuthKeySize - offset) {
    log_error("Authorization failed: required auth1 fields not found.");
    return std::nullopt;
  }

  const std::string partialkey = encode_base64(
      std::string_view(kAuthKeyValue).substr(static_cast<std::size_t>(offset), static_cast<std::size_t>(length)));
  std::string auth2_url = "https://radiko.jp/v2/api/auth2";
  if (!session_id.empty()) auth2_url += "?radiko_session=" + session_id;

  // The session ID (in the URL) and the auth token go through stdin, not argv.
  const auto auth2_body = curl_text(curl_command({
      "--header", "X-Radiko-Device: pc",
      "--header", "X-Radiko-User: dummy_user",
      "--header", "X-Radiko-PartialKey: " + partialkey,
      "--config", "-"}),
      curl_config_option("header", "X-Radiko-AuthToken: " + *authtoken)
      + curl_config_option("url", auth2_url));
  if (!auth2_body) return std::nullopt;

  const std::string normalized = trim_crlf(*auth2_body);
  if (normalized.empty() || normalized == "OUT") {
    log_error("Authorization failed: auth2 returned empty/OUT.");
    return std::nullopt;
  }

  const std::size_t comma = normalized.find(',');
  if (comma == std::string::npos || comma == 0) {
    log_error("Authorization failed: area_id not found.");
    return std::nullopt;
  }

  RadikoAuthState state;
  state.authtoken = *authtoken;
  state.area_id = normalized.substr(0, comma);
  return state;
}

std::optional<bool> is_station_available_in_area(
    const std::string& station_id,
    const std::string& area_id) {
  if (station_id.empty() || area_id.empty()) return std::nullopt;

  const auto xml = curl_get_text("https://radiko.jp/v3/station/list/" + area_id + ".xml");
  if (!xml) return std::nullopt;

  return xml->find("<id>" + station_id + "</id>") != std::string::npos;
}

void logout_from_radiko(const std::string& radiko_session) {
  if (radiko_session.empty()) return;
  // Not cancellable: logout is the clean-up that runs while an interrupt unwinds.
  std::string out;
  run_command_capture(curl_command({
      "--request", "POST", "--config", "-",
      "https://radiko.jp/v4/api/member/logout"}), out,
      curl_config_option("data-urlencode", "radiko_session=" + radiko_session), false);
}

}  // namespace radicc
