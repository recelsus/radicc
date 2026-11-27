#pragma once

#include <stdexcept>
#include <string>

namespace radicc {

class RadiccError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

[[noreturn]] inline void fail(const std::string& message) {
  throw RadiccError(message);
}

}  // namespace radicc
