#pragma once

#include <cstdint>
#include <string_view>
#include <variant>

namespace orderbook {

enum class DecimalError : std::uint8_t { Malformed, TooManyDecimals, Overflow };

// Parses digits, optionally followed by a dot and 1 to 8 digits, and scales the
// result by 10^8: "0.1" gives 10'000'000. Never rounds. Signs, exponents, spaces
// and forms such as ".5" or "5." are malformed.
std::variant<std::int64_t, DecimalError> parse_decimal(std::string_view text);

}  // namespace orderbook
