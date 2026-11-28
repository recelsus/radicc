#pragma once

#include <functional>
#include <string>

namespace radicc {

enum class LogLevel {
  info,     // progress such as login, schedule lookup and recording steps
  warning,  // recoverable problems, e.g. login failed or cover image unavailable
  error,    // details of a failure; the failure itself is also thrown as RadiccError
};

// Receives radicc's progress messages. It is called synchronously on the thread that
// runs record() or resolve(), must not throw (exceptions are swallowed) and should
// return quickly. When no callback is set, messages are written to stderr.
using LogCallback = std::function<void(LogLevel level, const std::string& message)>;

}  // namespace radicc
