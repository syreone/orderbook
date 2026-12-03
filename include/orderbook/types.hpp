#pragma once

#include <cstdint>

namespace orderbook {

// Whole numbers, so they are exact. Floats could not represent most decimal prices exactly.
// SymbolSpec says what one unit is worth for each pair.
using Price = std::int64_t;     // a number of ticks
using Quantity = std::int64_t;  // a number of SymbolSpec::quantity_unit()

inline constexpr int kDecimals = 8;
inline constexpr std::int64_t kScale = 100'000'000;  // 10^kDecimals

// The rules of one pair, from exchangeInfo. Both sizes are in units of 10^-8 and above 0.
struct SymbolSpec {
  std::int64_t tick_size = 1;  // Binance filters.md, "PRICE_FILTER": the step of prices
  std::int64_t step_size = 1;  // Binance filters.md, "LOT_SIZE": the step of quantities

  // A thousandth of the step, because real books hold quantities between two steps
  // (docs/decisions.md, decision 10). Never finer than 10^-8, Binance's own limit.
  constexpr std::int64_t quantity_unit() const {
    return step_size % 1000 == 0 ? step_size / 1000 : 1;
  }

  friend bool operator==(const SymbolSpec&, const SymbolSpec&) = default;
};

struct Level {
  Price price{};
  Quantity quantity{};

  friend bool operator==(const Level&, const Level&) = default;
};

}  // namespace orderbook
