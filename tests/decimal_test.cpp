#include "orderbook/decimal.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <string_view>
#include <variant>

namespace {

using orderbook::DecimalError;
using orderbook::parse_decimal;

// The expected values are written by hand, never computed with the code under test.
void expect_value(std::string_view text, std::int64_t expected) {
  const auto result = parse_decimal(text);
  const auto* value = std::get_if<std::int64_t>(&result);
  ASSERT_NE(value, nullptr) << "rejected: \"" << text << '"';
  EXPECT_EQ(*value, expected) << '"' << text << '"';
}

void expect_error(std::string_view text, DecimalError expected) {
  const auto result = parse_decimal(text);
  const auto* error = std::get_if<DecimalError>(&result);
  ASSERT_NE(error, nullptr) << "accepted: \"" << text << '"';
  EXPECT_EQ(*error, expected) << '"' << text << '"';
}

TEST(Decimal, WholeNumbers) {
  expect_value("0", 0);
  expect_value("1", 100'000'000);
  expect_value("10", 1'000'000'000);
  expect_value("100000", 10'000'000'000'000);
}

TEST(Decimal, Fractions) {
  expect_value("0.1", 10'000'000);
  expect_value("0.0024", 240'000);
  expect_value("3.14", 314'000'000);
  expect_value("0.00000001", 1);
  expect_value("12345678.87654321", 1'234'567'887'654'321);
}

TEST(Decimal, TrailingZeros) {
  expect_value("0.00000000", 0);
  expect_value("100000.0", 10'000'000'000'000);
  expect_value("100000.00000000", 10'000'000'000'000);
}

TEST(Decimal, LeadingZeros) {
  expect_value("007", 700'000'000);
  expect_value("00.5", 50'000'000);
  expect_value("000000000000000000000000000001", 100'000'000);
}

TEST(Decimal, ValuesAFloatWouldRound) {
  expect_value("0.3", 30'000'000);
  expect_value("90071992.54740993", 9'007'199'254'740'993);  // 2^53 + 1
}

TEST(Decimal, Malformed) {
  for (const std::string_view text :
       {"",   ".",   ".5",  "5.",    "-1",   "+1",  "-0",  "1e5",  "1E5", "1e-5", "0x10", " 1",
        "1 ", "1 0", "1,5", "1.2.3", "1..2", "abc", "12a", "1.2a", "nan", "inf",  "1.-5", "1.+5"}) {
    expect_error(text, DecimalError::Malformed);
  }
}

TEST(Decimal, EmbeddedNullByteIsMalformed) {
  expect_error(std::string_view("1\0", 2), DecimalError::Malformed);
}

TEST(Decimal, MoreThanEightDecimals) {
  expect_error("0.000000001", DecimalError::TooManyDecimals);
  expect_error("1.123456789", DecimalError::TooManyDecimals);
  // Rejected even though dropping the last zero would be exact.
  expect_error("1.000000000", DecimalError::TooManyDecimals);
}

TEST(Decimal, OverflowBoundary) {
  expect_value("92233720368.54775807", INT64_MAX);
  expect_error("92233720368.54775808", DecimalError::Overflow);
  expect_error("92233720368.6", DecimalError::Overflow);
  expect_value("92233720368", 9'223'372'036'800'000'000);
  expect_error("92233720369", DecimalError::Overflow);
  expect_error("9223372036854775807", DecimalError::Overflow);
  expect_error("99999999999999999999999999999999", DecimalError::Overflow);
}

TEST(Decimal, RealBttcQuantityDoesNotFit) {
  // Seen in the BTTCUSDT snapshot on 2026-12-03. See docs/decisions.md.
  expect_error("1205980169260.0", DecimalError::Overflow);
}

}  // namespace
