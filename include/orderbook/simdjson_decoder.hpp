#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "orderbook/decoder.hpp"

namespace orderbook {

// The same job as JsonDecoder, with simdjson On-Demand. It keeps buffers between messages,
// so one decoder must not be used by two threads at once.
//
// On-Demand reads only the fields it is asked for. The contents of unknown fields are skipped
// and not fully checked. Everything we use is checked as strictly as in JsonDecoder.
class SimdjsonDecoder final : public Decoder {
 public:
  explicit SimdjsonDecoder(const SymbolSpec& spec);
  ~SimdjsonDecoder() override;
  SimdjsonDecoder(const SimdjsonDecoder&) = delete;
  SimdjsonDecoder& operator=(const SimdjsonDecoder&) = delete;

  DecodeResult decode(std::string_view json, DepthSnapshot& out) const override;
  DecodeResult decode(std::string_view json, DepthUpdate& out) const override;

  // Which CPU instructions On-Demand was compiled for. It depends on the compiler flags.
  static std::string implementation();

 private:
  // Hides simdjson's large header from everything that includes this one.
  struct Parser;
  std::unique_ptr<Parser> parser_;
  DecimalUnit price_unit_;
  DecimalUnit quantity_unit_;
};

}  // namespace orderbook
