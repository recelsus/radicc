#pragma once

namespace radicc {

// Radiko timefree ranges, in days. Accounts get the default range, or the longest one
// with the timefree30 entitlement. The longest range is also the limit for lookups made
// without knowing the account (resolve/fetch, CLI pre-checks) and for -Nd.
constexpr int kDefaultTimefreeDays = 7;
constexpr int kLongestTimefreeDays = 30;

}  // namespace radicc
