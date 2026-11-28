#pragma once

#include <radicc/log.h>

#include <string>

namespace radicc {

// Sends a message to the callback installed on this thread by ScopedLogCallback,
// or to stderr when none is installed.
void log_message(LogLevel level, const std::string& message);
inline void log_info(const std::string& message) { log_message(LogLevel::info, message); }
inline void log_warning(const std::string& message) { log_message(LogLevel::warning, message); }
inline void log_error(const std::string& message) { log_message(LogLevel::error, message); }

// Installs a callback for the current thread for the lifetime of this object, so that
// concurrent requests on different threads keep their own callbacks.
class ScopedLogCallback {
 public:
  explicit ScopedLogCallback(LogCallback callback);
  ~ScopedLogCallback();
  ScopedLogCallback(const ScopedLogCallback&) = delete;
  ScopedLogCallback& operator=(const ScopedLogCallback&) = delete;

 private:
  LogCallback callback_;
  const LogCallback* previous_;
};

}  // namespace radicc
