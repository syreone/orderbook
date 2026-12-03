#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <variant>

namespace orderbook {

enum class DecimalError : std::uint8_t { Malformed, TooManyDecimals, NotAMultiple, Overflow };

// Parses digits, optionally followed by a dot and 1 to 8 digits, and scales the
// result by 10^8: "0.1" gives 10'000'000. Never rounds. Signs, exponents, spaces
// and forms such as ".5" or "5." are malformed.
std::variant<std::int64_t, DecimalError> parse_decimal(std::string_view text);

// What one whole number stands for, for example one tick. It is split once here, so that
// parsing doesn't have to: 0.25 is 25 times 10^-2, so `multiple` 25 and `decimals` 2.
class DecimalUnit {
 public:
  // `size` is in units of 10^-8 and must be above 0.
  explicit DecimalUnit(std::int64_t size) : multiple_(size) {
    while (decimals_ > 0 && multiple_ % 10 == 0) {
      multiple_ /= 10;
      --decimals_;
    }
  }
  std::int64_t multiple() const { return multiple_; }
  std::size_t decimals() const { return decimals_; }

 private:
  std::int64_t multiple_;
  std::size_t decimals_ = 8;
};

// Accepts the same texts as parse_decimal, but returns the number of whole units.
// It never rounds: anything that is not a whole number of units is an error.
std::variant<std::int64_t, DecimalError> parse_scaled(std::string_view text,
                                                      const DecimalUnit& unit);

}  // namespace orderbook
