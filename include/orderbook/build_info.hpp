#pragma once

#include <string_view>

namespace orderbook {

// Benchmarks print this next to their numbers, so a result always says which
// compiler produced it.
constexpr std::string_view compiler() {
  // Clang also defines __GNUC__, so it has to be checked first.
#if defined(__clang__)
  return "clang " __clang_version__;
#elif defined(__GNUC__)
  return "gcc " __VERSION__;
#else
  return "unknown";
#endif
}

}  // namespace orderbook
