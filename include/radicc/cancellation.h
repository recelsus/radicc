#pragma once

namespace radicc {

// Process-wide cooperative cancellation, e.g. for SIGINT/SIGTERM or server shutdown.
//
// request_cancellation() is async-signal-safe. It stops the curl processes radicc is
// waiting for and makes libav abort blocking I/O; the running record()/resolve() then
// throws RadiccError("Interrupted.") after removing its temporary file and logging out
// of Radiko. While the request is set, new calls fail immediately.
//
// Cancellation currently applies to every operation in the process. A per-request
// cancellation token may be added to RecordRequest in a future version.
void request_cancellation() noexcept;
bool cancellation_requested() noexcept;
// Clears the request so that a host that keeps running can start new operations.
void reset_cancellation() noexcept;

// Deletes the temporary files of recordings in progress. Async-signal-safe: call it
// from a signal handler when the process is about to terminate without unwinding.
void remove_pending_recordings() noexcept;

}  // namespace radicc
