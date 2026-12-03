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
  return parse_scaled(text, DecimalUnit(1));
}

std::variant<std::int64_t, DecimalError> parse_scaled(std::string_view text,
                                                      const DecimalUnit& unit) {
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

  // Digits finer than the unit must be zeros. They are dropped before the number is built:
  // that is what makes big quantities with a big unit fit in 64 bits.
  while (fraction.size() > unit.decimals()) {
    if (fraction.back() != '0') return DecimalError::NotAMultiple;
    fraction.remove_suffix(1);
  }

  std::int64_t value = 0;
  for (const char c : whole) {
    if (!append_digit(value, c - '0')) return DecimalError::Overflow;
  }
  for (const char c : fraction) {
    if (!append_digit(value, c - '0')) return DecimalError::Overflow;
  }
  // Missing decimals count as zeros: "0.1" is "0.10000000".
  for (auto i = fraction.size(); i < unit.decimals(); ++i) {
    if (!append_digit(value, 0)) return DecimalError::Overflow;
  }
  // Most units are a power of ten, and then there is nothing left to divide by.
  if (unit.multiple() == 1) return value;
  if (value % unit.multiple() != 0) return DecimalError::NotAMultiple;
  return value / unit.multiple();
}

}  // namespace orderbook
