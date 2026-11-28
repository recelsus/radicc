#pragma once

#include <radicc/cancellation.h>

#include <sys/types.h>

namespace radicc {

// Throws RadiccError("Interrupted.") when cancellation has been requested.
void throw_if_cancelled();

// Child processes that request_cancellation() should terminate.
// track_child_process returns a slot index, or -1 when no slot is free.
int track_child_process(pid_t pid) noexcept;
void untrack_child_process(int slot) noexcept;

}  // namespace radicc
