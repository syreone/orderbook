#pragma once

#include <cstdint>
#include <string_view>

#include "orderbook/decimal.hpp"
#include "orderbook/messages.hpp"

namespace orderbook {

// Why a message was not decoded. The live client needs to know: a number error is a data
// error that a new snapshot can't fix, so that pair stops (docs/decisions.md, decision 10).
enum class DecodeStatus : std::uint8_t {
  Ok,
  Malformed,        // not JSON, a field is missing or has the wrong type, or a number is not a
                    // plain decimal
  OtherEvent,       // a valid update object, but "e" is not "depthUpdate"
  TooManyDecimals,  // a number has more than 8 decimals
  NotAMultiple,     // a number is not a whole number of ticks or quantity units
  Overflow,         // a number does not fit in int64
};

const char* to_string(DecodeStatus status);

// A Malformed number stays Malformed; the other number errors keep their kind.
constexpr DecodeStatus to_decode_status(DecimalError error) {
  switch (error) {
    case DecimalError::Malformed:
      return DecodeStatus::Malformed;
    case DecimalError::TooManyDecimals:
      return DecodeStatus::TooManyDecimals;
    case DecimalError::NotAMultiple:
      return DecodeStatus::NotAMultiple;
    case DecimalError::Overflow:
      return DecodeStatus::Overflow;
  }
  return DecodeStatus::Malformed;
}

// Converts to true only for Ok, so `if (!decoder.decode(...))` still reads naturally.
struct DecodeResult {
  DecodeStatus status = DecodeStatus::Ok;

  explicit operator bool() const { return status == DecodeStatus::Ok; }
  friend bool operator==(const DecodeResult&, const DecodeResult&) = default;
};

// Each decode clears `out` first. If the result is not Ok, `out` may be partly filled and
// must not be used. When a message has several problems, which one is reported is not
// fixed: it depends on the order of the fields.
class Decoder {
 public:
  virtual ~Decoder() = default;
  virtual DecodeResult decode(std::string_view json, DepthSnapshot& out) const = 0;
  virtual DecodeResult decode(std::string_view json, DepthUpdate& out) const = 0;
};

// Reads the JSON with nlohmann/json and the numbers with parse_scaled. One decoder is for
// one pair, because the pair's SymbolSpec decides what a price and a quantity mean.
class JsonDecoder final : public Decoder {
 public:
  explicit JsonDecoder(const SymbolSpec& spec)
      : price_unit_(spec.tick_size), quantity_unit_(spec.quantity_unit()) {}

  DecodeResult decode(std::string_view json, DepthSnapshot& out) const override;
  DecodeResult decode(std::string_view json, DepthUpdate& out) const override;

 private:
  DecimalUnit price_unit_;
  DecimalUnit quantity_unit_;
};

}  // namespace orderbook
