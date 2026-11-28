#include "utils/log.h"

#include <iostream>

namespace radicc {
namespace {

thread_local const LogCallback* g_current_callback = nullptr;

}  // namespace

void log_message(LogLevel level, const std::string& message) {
  if (g_current_callback && *g_current_callback) {
    try {
      (*g_current_callback)(level, message);
    } catch (...) {
      // A logging failure must never change the outcome of an operation.
    }
    return;
  }
  std::cerr << message << std::endl;
}

ScopedLogCallback::ScopedLogCallback(LogCallback callback)
    : callback_(std::move(callback)), previous_(g_current_callback) {
  g_current_callback = &callback_;
}

ScopedLogCallback::~ScopedLogCallback() {
  g_current_callback = previous_;
}

}  // namespace radicc
