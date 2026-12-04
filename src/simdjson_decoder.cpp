#include "orderbook/simdjson_decoder.hpp"

#include <simdjson.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <variant>
#include <vector>

#include "orderbook/decimal.hpp"

namespace orderbook {

namespace ondemand = simdjson::ondemand;

struct SimdjsonDecoder::Parser {
  ondemand::parser parser;
  std::vector<char> buffer;

  // simdjson may read SIMDJSON_PADDING bytes past the end of the text. The caller's text has
  // no such room, so it is copied. The copy is part of the decode time.
  bool start(std::string_view json, ondemand::document& document) {
    const std::size_t needed = json.size() + simdjson::SIMDJSON_PADDING;
    if (buffer.size() < needed) buffer.resize(needed);
    if (!json.empty()) std::memcpy(buffer.data(), json.data(), json.size());
    return parser.iterate(buffer.data(), json.size(), buffer.size()).get(document) ==
           simdjson::SUCCESS;
  }
};

namespace {

// `error` is set only when a number is rejected, so the caller can say which kind it was.
bool read_number(ondemand::value value, const DecimalUnit& unit, std::int64_t& out,
                 DecodeStatus& error) {
  std::string_view text;
  if (value.get_string().get(text) != simdjson::SUCCESS) return false;
  const auto result = parse_scaled(text, unit);
  if (const auto* failure = std::get_if<DecimalError>(&result)) {
    error = to_decode_status(*failure);
    return false;
  }
  out = std::get<std::int64_t>(result);
  return true;
}

// One [price, quantity] pair of strings.
bool read_level(ondemand::value value, const DecimalUnit& price_unit,
                const DecimalUnit& quantity_unit, Level& out, DecodeStatus& error) {
  ondemand::array entry;
  if (value.get_array().get(entry) != simdjson::SUCCESS) return false;
  int count = 0;
  for (auto element : entry) {
    ondemand::value number;
    if (element.get(number) != simdjson::SUCCESS) return false;
    if (count == 0) {
      if (!read_number(number, price_unit, out.price, error)) return false;
    } else if (count == 1) {
      if (!read_number(number, quantity_unit, out.quantity, error)) return false;
    } else {
      return false;
    }
    ++count;
  }
  return count == 2;
}

bool read_levels(ondemand::value value, const DecimalUnit& price_unit,
                 const DecimalUnit& quantity_unit, std::vector<Level>& out, DecodeStatus& error) {
  out.clear();  // if a key comes twice, the last one counts, as in JsonDecoder
  ondemand::array levels;
  if (value.get_array().get(levels) != simdjson::SUCCESS) return false;
  for (auto element : levels) {
    ondemand::value entry;
    Level level;
    if (element.get(entry) != simdjson::SUCCESS ||
        !read_level(entry, price_unit, quantity_unit, level, error)) {
      return false;
    }
    out.push_back(level);
  }
  return true;
}

bool read_id(ondemand::value value, std::optional<std::uint64_t>& out) {
  std::uint64_t id = 0;
  if (value.get_uint64().get(id) != simdjson::SUCCESS) return false;
  out = id;
  return true;
}

// Calls `read(key, value)` for every field, whatever their order. `read` returns false to
// reject the message. Also rejects text after the closing brace.
template <class Read>
bool for_each_field(ondemand::document& document, Read read) {
  ondemand::object object;
  if (document.get_object().get(object) != simdjson::SUCCESS) return false;
  for (auto field : object) {
    std::string_view key;
    ondemand::value value;
    if (field.unescaped_key().get(key) != simdjson::SUCCESS ||
        field.value().get(value) != simdjson::SUCCESS || !read(key, value)) {
      return false;
    }
  }
  return document.at_end();
}

}  // namespace

SimdjsonDecoder::SimdjsonDecoder(const SymbolSpec& spec)
    : parser_(std::make_unique<Parser>()),
      price_unit_(spec.tick_size),
      quantity_unit_(spec.quantity_unit()) {}

SimdjsonDecoder::~SimdjsonDecoder() = default;

std::string SimdjsonDecoder::implementation() { return simdjson::builtin_implementation()->name(); }

DecodeResult SimdjsonDecoder::decode(std::string_view json, DepthSnapshot& out) const {
  out.last_update_id.reset();
  out.bids.clear();
  out.asks.clear();

  ondemand::document document;
  if (!parser_->start(json, document)) return {DecodeStatus::Malformed};
  DecodeStatus error = DecodeStatus::Malformed;
  bool bids = false;
  bool asks = false;
  const auto read = [&](std::string_view key, ondemand::value& value) {
    if (key == "lastUpdateId") return read_id(value, out.last_update_id);
    if (key == "bids") {
      return bids = read_levels(value, price_unit_, quantity_unit_, out.bids, error);
    }
    if (key == "asks") {
      return asks = read_levels(value, price_unit_, quantity_unit_, out.asks, error);
    }
    return true;
  };
  const bool ok = for_each_field(document, read) && bids && asks;
  return {ok ? DecodeStatus::Ok : error};
}

DecodeResult SimdjsonDecoder::decode(std::string_view json, DepthUpdate& out) const {
  out.first_update_id.reset();
  out.final_update_id.reset();
  out.symbol.clear();
  out.bids.clear();
  out.asks.clear();

  ondemand::document document;
  if (!parser_->start(json, document)) return {DecodeStatus::Malformed};
  DecodeStatus error = DecodeStatus::Malformed;
  bool event = false;
  bool symbol = false;
  bool bids = false;
  bool asks = false;
  const auto read = [&](std::string_view key, ondemand::value& value) {
    if (key == "e") {
      std::string_view text;
      if (value.get_string().get(text) != simdjson::SUCCESS) return false;
      // web-socket-streams.md, "Server Shutdown": the same connection can also carry
      // {"e":"serverShutdown",...}. The caller decides what to do with it.
      if (text != "depthUpdate") error = DecodeStatus::OtherEvent;
      return event = text == "depthUpdate";
    }
    if (key == "s") {
      std::string_view text;
      symbol = value.get_string().get(text) == simdjson::SUCCESS;
      if (symbol) out.symbol = text;
      return symbol;
    }
    if (key == "U") return read_id(value, out.first_update_id);
    if (key == "u") return read_id(value, out.final_update_id);
    if (key == "b") return bids = read_levels(value, price_unit_, quantity_unit_, out.bids, error);
    if (key == "a") return asks = read_levels(value, price_unit_, quantity_unit_, out.asks, error);
    return true;
  };
  const bool ok = for_each_field(document, read) && event && symbol && bids && asks;
  return {ok ? DecodeStatus::Ok : error};
}

}  // namespace orderbook
