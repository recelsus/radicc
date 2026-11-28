#pragma once

#include <radicc/error.h>

#include <string>

namespace radicc {

[[noreturn]] inline void fail(const std::string& message) {
  throw RadiccError(message);
}

}  // namespace radicc
