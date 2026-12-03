#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "orderbook/types.hpp"

namespace orderbook {

// The ids are optional because the sample messages in Raven's brief have none.
// The book ignores them; they are kept for sequence checks in the live client.

// Binance rest-api.md, "Order book" (GET /api/v3/depth).
struct DepthSnapshot {
  std::optional<std::uint64_t> last_update_id;  // "lastUpdateId"
  std::vector<Level> bids;                      // "Bid orders. Each entry is [price, quantity]."
  std::vector<Level> asks;
};

// Binance web-socket-streams.md, "Diff. Depth Stream".
struct DepthUpdate {
  std::optional<std::uint64_t> first_update_id;  // "U": "First update ID in event"
  std::optional<std::uint64_t> final_update_id;  // "u": "Final update ID in event"
  std::string symbol;                            // "s"
  std::vector<Level> bids;                       // "b": "Bids to be updated"
  std::vector<Level> asks;                       // "a": "Asks to be updated"
};

}  // namespace orderbook
