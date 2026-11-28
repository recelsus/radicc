#include <radicc/record.h>

#include "core/cancellation.h"
#include "core/output_path.h"
#include "core/radiko_auth.h"
#include "core/radiko_programs.h"
#include "core/radiko_recorder.h"
#include "core/radiko_stream.h"
#include "core/url_parser.h"
#include "utils/date.h"
#include "utils/error.h"
#include "utils/log.h"

#include <cstdint>
#include <ctime>
#include <optional>

namespace radicc {
namespace {

constexpr std::int64_t kDaySeconds = 86400;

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

struct BroadcastTarget {
  std::string station_id;
  std::string ft;
};

// Validates the request without any network access.
BroadcastTarget parse_target(const RecordRequest& request) {
  if (request.output_dir.empty()) fail("RecordRequest.output_dir is required.");
  const bool has_url = !request.url.empty();
  const bool has_station = !request.station_id.empty() || !request.ft.empty();
  if (has_url == has_station) fail("Specify either station_id and ft, or url.");

  if (has_url) {
    const auto parsed = parse_radiko_url(request.url);
    if (!parsed) fail("Invalid Radiko timeshift URL: " + request.url);
    return {parsed->station_id, parsed->ft};
  }
  if (request.station_id.empty() || !is_valid_datetime14(request.ft)) {
    fail("station_id and a valid ft (YYYYMMDDHHMMSS) are required.");
  }
  return {request.station_id, request.ft};
}

void validate_program_age(const std::string& ft, int max_timefree_days) {
  const std::int64_t now = std::time(nullptr);
  const std::int64_t start_time = to_unixtime_jst(ft);
  if (start_time < 0) fail("Invalid broadcast datetime.");
  if (start_time > now) fail("Program points to a future broadcast.");
  if (now - start_time > static_cast<std::int64_t>(max_timefree_days) * kDaySeconds) {
    fail("Broadcast is outside the available "
        + std::to_string(max_timefree_days) + "-day Radiko timefree range.");
  }
}

std::optional<RadikoLoginSession> login_if_configured(const std::optional<RadikoCredentials>& credentials) {
  if (!credentials || credentials->user.empty() || credentials->pass.empty()) {
    log_info("No Radiko credentials provided; proceeding without login.");
    return std::nullopt;
  }
  log_info("Radiko credentials provided; attempting login.");
  auto login = login_to_radiko(credentials->user, credentials->pass);
  if (login) {
    log_info(std::string("Radiko login succeeded; areafree: ") + (login->is_areafree ? "enabled" : "disabled"));
  } else {
    log_warning("Login failed, proceeding without Radiko Premium access.");
  }
  return login;
}

// Looks the broadcast up in the schedule (always, so that the request is checked
// against Radiko's own data) and applies the request's metadata overrides.
RecordResult resolve_broadcast(const RecordRequest& request, const BroadcastTarget& target, int max_timefree_days) {
  validate_program_age(target.ft, max_timefree_days);
  const auto info = find_program_by_station_ft(target.station_id, target.ft);
  if (!info) fail("Broadcast not found in the Radiko schedule: " + target.station_id + " " + target.ft);

  RecordResult result;
  result.station_id = target.station_id;
  result.title = request.title.empty() ? info->title : request.title;
  result.artist = request.artist.empty() ? info->pfm : request.artist;
  result.image_url = request.image_url.empty() ? info->image_url : request.image_url;
  result.ft = info->ft;
  result.to = info->to;
  result.duration_minutes = minutes_between(info->ft, info->to);
  if (!is_valid_datetime14(result.to) || result.duration_minutes <= 0) {
    fail("The Radiko schedule has no valid end time for " + target.station_id + " " + target.ft + ".");
  }
  return result;
}

void record_stream(const RecordResult& result, const std::string& output_path, const RadikoSession& session) {
  log_info("Starting Radiko authorization.");
  const auto auth_state = authorize_radiko(session.session_id());
  if (!auth_state) fail("Authorization failed.");
  log_info("Radiko authorization succeeded: area=" + auth_state->area_id);

  const auto station_available = is_station_available_in_area(result.station_id, auth_state->area_id);
  if (!session.is_areafree() && station_available.has_value() && !*station_available) {
    fail("Station " + result.station_id + " is outside authorized area "
        + auth_state->area_id + ". Radiko Premium login is required.");
  }
  const bool use_areafree_stream = session.is_areafree() && !station_available.value_or(false);
  log_info(std::string("Station availability: ")
      + (station_available.has_value() ? (*station_available ? "local" : "outside area") : "unknown")
      + ", stream mode: " + (use_areafree_stream ? "areafree" : "local"));

  const auto stream_plan = build_timefree_stream_plan(
      result.station_id, result.ft, result.to, use_areafree_stream, *auth_state);
  if (!stream_plan) fail("Failed to resolve timefree stream request.");
  std::size_t chunk_count = 0;
  for (const auto& source : stream_plan->sources) chunk_count += source.chunks.size();
  log_info("Timefree stream plan resolved: sources=" + std::to_string(stream_plan->sources.size())
      + ", chunks=" + std::to_string(chunk_count));

  const RecordingMetadata metadata{result.artist, result.title, result.image_url};
  record_radiko(*stream_plan, output_path, metadata);
}

RecordResult run(const RecordRequest& request, bool record_audio) {
  const ScopedLogCallback log_scope(request.log);
  throw_if_cancelled();
  const BroadcastTarget target = parse_target(request);
  // Fail before logging in or fetching schedules when the recording could not be saved.
  if (record_audio) ensure_output_directory_writable(request.output_dir);

  const RadikoSession session(login_if_configured(request.credentials));
  const int max_timefree_days = session.max_timefree_days();
  log_info("Radiko timefree range: " + std::to_string(max_timefree_days) + " days ("
      + (session.has_account_range() ? "account" : "default") + ")");

  RecordResult result = resolve_broadcast(request, target, max_timefree_days);
  log_info("Resolved broadcast: station=" + result.station_id
      + ", duration_minutes=" + std::to_string(result.duration_minutes));
  const OutputPaths paths = resolve_output_paths(
      request.output_dir, request.filename, result.title, request.subdirectory, result.ft, request.date_offset);
  result.subdirectory = paths.dir_name;
  result.directory = paths.directory_path;
  result.filename = paths.filename;
  result.file_path = paths.absolute_path;

  if (record_audio) {
    // The subdirectory is known only now; check it before authorization.
    ensure_output_directory_writable(paths.directory_path);
    record_stream(result, paths.output_path, session);
  }
  return result;
}

}  // namespace

RecordResult record(const RecordRequest& request) {
  return run(request, true);
}

RecordResult resolve(const RecordRequest& request) {
  return run(request, false);
}

}  // namespace radicc
