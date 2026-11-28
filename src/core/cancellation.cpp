#include "core/cancellation.h"

#include "utils/error.h"

#include <atomic>
#include <csignal>

#include <signal.h>

namespace radicc {
namespace {

static_assert(std::atomic<bool>::is_always_lock_free, "the flag must be async-signal-safe");
static_assert(std::atomic<pid_t>::is_always_lock_free, "child slots must be async-signal-safe");

constexpr int kChildSlotCount = 32;
std::atomic<bool> g_cancel_requested{false};
std::atomic<pid_t> g_child_slots[kChildSlotCount];  // 0 means free

}  // namespace

void request_cancellation() noexcept {
  g_cancel_requested.store(true);
  for (auto& slot : g_child_slots) {
    const pid_t pid = slot.load();
    if (pid > 0) kill(pid, SIGTERM);
  }
}

bool cancellation_requested() noexcept {
  return g_cancel_requested.load();
}

void throw_if_cancelled() {
  if (cancellation_requested()) fail("Interrupted.");
}

void reset_cancellation() noexcept {
  g_cancel_requested.store(false);
}

int track_child_process(pid_t pid) noexcept {
  for (int index = 0; index < kChildSlotCount; ++index) {
    pid_t expected = 0;
    if (g_child_slots[index].compare_exchange_strong(expected, pid)) {
      // A request that raced with the registration still reaches this child.
      if (g_cancel_requested.load()) kill(pid, SIGTERM);
      return index;
    }
  }
  return -1;
}

void untrack_child_process(int slot) noexcept {
  if (slot >= 0 && slot < kChildSlotCount) g_child_slots[slot].store(0);
}

}  // namespace radicc
