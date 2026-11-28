#pragma once

#include <stdexcept>

namespace radicc {

// Every failure reported by radicc (invalid request, Radiko or network errors,
// recording failures, interruption) is thrown as RadiccError with a readable message.
class RadiccError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

}  // namespace radicc
