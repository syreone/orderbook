#pragma once

#include <string_view>

#include "orderbook/decimal.hpp"
#include "orderbook/messages.hpp"

namespace orderbook {

// Each decode clears `out` first. It returns false if the message is not valid;
// `out` may then be partly filled and must not be used.
class Decoder {
 public:
  virtual ~Decoder() = default;
  virtual bool decode(std::string_view json, DepthSnapshot& out) const = 0;
  virtual bool decode(std::string_view json, DepthUpdate& out) const = 0;
};

// Reads the JSON with nlohmann/json and the numbers with parse_scaled. One decoder is for
// one pair, because the pair's SymbolSpec decides what a price and a quantity mean.
class JsonDecoder final : public Decoder {
 public:
  explicit JsonDecoder(const SymbolSpec& spec)
      : price_unit_(spec.tick_size), quantity_unit_(spec.quantity_unit()) {}

  bool decode(std::string_view json, DepthSnapshot& out) const override;
  bool decode(std::string_view json, DepthUpdate& out) const override;

 private:
  DecimalUnit price_unit_;
  DecimalUnit quantity_unit_;
};

}  // namespace orderbook
