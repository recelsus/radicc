#include "service/record_service.h"

#include "core/radiko_auth.h"
#include "core/radiko_recorder.h"
#include "core/radiko_stream.h"
#include "utils/environment.h"
#include "utils/error.h"
#include "utils/text.h"

#include <iostream>
#include <optional>
#include <sstream>

namespace radicc {
namespace {

// Holds an optional Radiko login and logs out when it goes out of scope,
// including when resolution or recording throws.
class RadikoSession {
 public:
  explicit RadikoSession(std::optional<RadikoLoginSession> login) : login_(std::move(login)) {}
  ~RadikoSession() {
    if (login_) logout_from_radiko(login_->session_id);
  }
  RadikoSession(const RadikoSession&) = delete;
  RadikoSession& operator=(const RadikoSession&) = delete;

  std::string session_id() const { return login_ ? login_->session_id : std::string(); }
  bool is_areafree() const { return login_ && login_->is_areafree; }
  bool has_account_range() const { return login_ && login_->has_timefree30.has_value(); }
  int max_timefree_days() const { return login_ && login_->has_timefree30.value_or(false) ? 30 : 7; }

 private:
  std::optional<RadikoLoginSession> login_;
};

std::optional<RadikoLoginSession> login_if_configured(bool quiet) {
  const auto credentials = read_radiko_credentials();
  if (!credentials) {
    if (!quiet) std::cerr << "No Radiko credentials found; proceeding without login." << std::endl;
    return std::nullopt;
  }
  std::cerr << "Radiko credentials found; attempting login." << std::endl;
  auto login = login_to_radiko(credentials->user, credentials->pass);
  if (login) {
    std::cerr << "Radiko login succeeded; areafree: "
              << (login->is_areafree ? "enabled" : "disabled") << std::endl;
  } else if (!quiet) {
    std::cerr << "Warning: Login failed, proceeding without Radiko Premium access." << std::endl;
  }
  return login;
}

void record_resolved_programme(const RecordExecutionResult& result, const RadikoSession& session) {
  const auto& resolved = result.resolved;
  std::cerr << "Starting Radiko authorization." << std::endl;
  const auto auth_state = authorize_radiko(session.session_id());
  if (!auth_state) fail("Authorization failed.");
  std::cerr << "Radiko authorization succeeded: area=" << auth_state->area_id << std::endl;

  const auto station_available = is_station_available_in_area(resolved.station_id, auth_state->area_id);
  if (!session.is_areafree() && station_available.has_value() && !*station_available) {
    fail("Station " + resolved.station_id + " is outside authorized area "
        + auth_state->area_id + ". Radiko Premium login is required.");
  }
  const bool use_areafree_stream = session.is_areafree() && !station_available.value_or(false);
  std::cerr << "Station availability: "
            << (station_available.has_value() ? (*station_available ? "local" : "outside area") : "unknown")
            << ", stream mode: " << (use_areafree_stream ? "areafree" : "local") << std::endl;

  const auto stream_plan = build_timefree_stream_plan(
      resolved.station_id, resolved.ft, resolved.to, use_areafree_stream, *auth_state);
  if (!stream_plan) fail("Failed to resolve timefree stream request.");
  std::size_t chunk_count = 0;
  for (const auto& source : stream_plan->sources) chunk_count += source.chunks.size();
  std::cerr << "Timefree stream plan resolved: sources=" << stream_plan->sources.size()
            << ", chunks=" << chunk_count << std::endl;

  const RecordingMetadata metadata{resolved.pfm, resolved.title, resolved.image_url};
  record_radiko(*stream_plan, result.paths.output_path, metadata);
}

}  // namespace

std::string programme_selector(const CommandOptions& options) {
  return options.id.empty() ? options.target : options.id;
}

RecordExecutionResult execute_record_request(const CommandOptions& options) {
  const std::string default_output_dir = default_output_directory();
  // Fail before logging in or fetching schedules when the recording could not be saved.
  if (!options.fetch_only) {
    ensure_output_directory_writable(resolve_output_root(default_output_dir, options.output));
  }

  const RadikoSession session(login_if_configured(options.json_output));
  const int max_timefree_days = session.max_timefree_days();
  std::cerr << "Radiko timefree range: " << max_timefree_days << " days ("
            << (session.has_account_range() ? "account" : "default") << ")" << std::endl;

  RecordExecutionResult result;
  result.resolved = resolve_record_command(options, max_timefree_days);
  std::cerr << "Resolved recording: station=" << result.resolved.station_id
            << ", duration_minutes=" << result.resolved.duration << std::endl;
  result.paths = resolve_output_paths(
      default_output_dir, options.output, options.filename, result.resolved.title,
      result.resolved.dir_name, result.resolved.ft, result.resolved.date_offset);

  if (!options.fetch_only) {
    // The programme's dir subdirectory is known only now; check it before authorization.
    ensure_output_directory_writable(result.paths.directory_path);
    record_resolved_programme(result, session);
  }
  return result;
}

std::string build_record_result_json(const CommandOptions& options, const RecordExecutionResult& result) {
  const auto& resolved = result.resolved;
  std::ostringstream json;
  json << '{'
       << "\"id\":\"" << json_escape(programme_selector(options)) << "\","
       << "\"station_id\":\"" << json_escape(resolved.station_id) << "\","
       << "\"start_time\":\"" << json_escape(resolved.ft) << "\","
       << "\"end_time\":\"" << json_escape(resolved.to) << "\","
       << "\"duration_minutes\":" << resolved.duration << ','
       << "\"output_file\":\"" << json_escape(result.paths.filename) << "\","
       << "\"filepath\":\"" << json_escape(result.paths.absolute_path) << "\","
       << "\"title\":\"" << json_escape(resolved.title) << "\","
       << "\"dir\":\"" << json_escape(result.paths.dir_name) << "\","
       << "\"directory\":\"" << json_escape(result.paths.directory_path) << "\","
       << "\"pfm\":\"" << json_escape(resolved.pfm) << "\","
       << "\"image_url\":\"" << json_escape(resolved.image_url) << "\","
       << "\"date\":\"" << json_escape(resolved.ft.substr(0, 8)) << "\","
       << "\"fetch_only\":" << (options.fetch_only ? "true" : "false")
       << '}';
  return json.str();
}

}  // namespace radicc
