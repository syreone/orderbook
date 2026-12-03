#pragma once

#include <cstdint>

namespace orderbook {

// Prices and quantities are whole numbers of 0.00000001 (10^-8), so they are
// exact. Floats could not represent most decimal prices exactly.
using Price = std::int64_t;
using Quantity = std::int64_t;

inline constexpr int kDecimals = 8;
inline constexpr std::int64_t kScale = 100'000'000;

struct Level {
  Price price{};
  Quantity quantity{};

  friend bool operator==(const Level&, const Level&) = default;
};

}  // namespace orderbook
