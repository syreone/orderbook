#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "orderbook/decoder.hpp"
#include "orderbook/messages.hpp"

namespace orderbook {

// The text of one recorded pair, as written by tools/record.py.
struct RawRecording {
  std::string snapshot;
  std::vector<std::string> updates;  // updates[0] is line 1 of updates.jsonl
  std::vector<std::string> checks;   // check_1.json, check_2.json, ...
};

// The same recording, decoded.
struct Recording {
  DepthSnapshot snapshot;
  std::vector<DepthUpdate> updates;
  std::vector<DepthSnapshot> checks;
};

// Reading files, decoding and applying are separate steps, so that each can be timed
// alone. Both functions return an error message, or nothing if all went well.
std::optional<std::string> read_recording(const std::filesystem::path& folder, RawRecording& out);
std::optional<std::string> decode_recording(const Decoder& decoder, const RawRecording& raw,
                                            Recording& out);

// The pair's price and quantity steps, from exchange_info.json.
std::optional<std::string> read_symbol_spec(const std::filesystem::path& folder, SymbolSpec& out);
// The same from the text of GET /api/v3/exchangeInfo?symbol=..., for the live client.
std::optional<std::string> parse_symbol_spec(std::string_view exchange_info, SymbolSpec& out);
// The REQUEST_WEIGHT limit per minute, or nothing if exchangeInfo doesn't list one.
std::optional<std::int64_t> parse_weight_per_minute(std::string_view exchange_info);

}  // namespace orderbook
