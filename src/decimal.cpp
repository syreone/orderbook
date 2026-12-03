#include "orderbook/decimal.hpp"

#include <limits>

#include "orderbook/types.hpp"

namespace orderbook {
namespace {

// Not std::isdigit: that depends on the locale and is undefined for negative chars.
bool all_digits(std::string_view text) {
  if (text.empty()) return false;
  for (const char c : text) {
    if (c < '0' || c > '9') return false;
  }
  return true;
}

// Returns false instead of overflowing, because signed overflow is undefined.
bool append_digit(std::int64_t& value, int digit) {
  // value * 10 + digit > max, rearranged so that nothing here can overflow.
  if (value > (std::numeric_limits<std::int64_t>::max() - digit) / 10) return false;
  value = value * 10 + digit;
  return true;
}

}  // namespace

std::variant<std::int64_t, DecimalError> parse_decimal(std::string_view text) {
  std::string_view whole = text;
  std::string_view fraction;

  const auto dot = text.find('.');
  if (dot != std::string_view::npos) {
    whole = text.substr(0, dot);
    fraction = text.substr(dot + 1);
    if (!all_digits(fraction)) return DecimalError::Malformed;
  }
  if (!all_digits(whole)) return DecimalError::Malformed;
  if (fraction.size() > kDecimals) return DecimalError::TooManyDecimals;

  std::int64_t value = 0;
  for (const char c : whole) {
    if (!append_digit(value, c - '0')) return DecimalError::Overflow;
  }
  for (const char c : fraction) {
    if (!append_digit(value, c - '0')) return DecimalError::Overflow;
  }
  // Missing decimals count as zeros: "0.1" is "0.10000000".
  for (auto i = fraction.size(); i < kDecimals; ++i) {
    if (!append_digit(value, 0)) return DecimalError::Overflow;
  }
  return value;
}

}  // namespace orderbook
