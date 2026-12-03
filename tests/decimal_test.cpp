#include "orderbook/decimal.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <string_view>
#include <variant>

#include "orderbook/types.hpp"

namespace {

using orderbook::DecimalError;
using orderbook::DecimalUnit;
using orderbook::parse_decimal;
using orderbook::parse_scaled;
using orderbook::SymbolSpec;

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

TEST(Decimal, RealBttcQuantityDoesNotFitAtEightDecimals) {
  // Seen in the BTTCUSDT snapshot on 2026-12-03. See docs/decisions.md.
  expect_error("1205980169260.0", DecimalError::Overflow);
}

void expect_scaled(std::string_view text, std::int64_t size, std::int64_t expected) {
  const auto result = parse_scaled(text, DecimalUnit(size));
  const auto* value = std::get_if<std::int64_t>(&result);
  ASSERT_NE(value, nullptr) << "rejected: \"" << text << "\" in units of " << size;
  EXPECT_EQ(*value, expected) << '"' << text << "\" in units of " << size;
}

void expect_scaled_error(std::string_view text, std::int64_t size, DecimalError expected) {
  const auto result = parse_scaled(text, DecimalUnit(size));
  const auto* error = std::get_if<DecimalError>(&result);
  ASSERT_NE(error, nullptr) << "accepted: \"" << text << "\" in units of " << size;
  EXPECT_EQ(*error, expected) << '"' << text << "\" in units of " << size;
}

TEST(Scaled, CountsWholeUnits) {
  expect_scaled("0", 1'000'000, 0);
  expect_scaled("0.01", 1'000'000, 1);
  expect_scaled("96384.12000000", 1'000'000, 9'638'412);
  expect_scaled("5", 1'000'000, 500);
  expect_scaled("0.30", 10'000'000, 3);
  expect_scaled("1.00000000", 1, 100'000'000);
}

TEST(Scaled, UnitsOfOneAndAbove) {
  expect_scaled("7", 100'000'000, 7);
  expect_scaled("7.00000000", 100'000'000, 7);
  expect_scaled("120.0", 1'000'000'000, 12);
  expect_scaled_error("125.0", 1'000'000'000, DecimalError::NotAMultiple);
}

TEST(Scaled, UnitsThatAreNotAPowerOfTen) {
  expect_scaled("1.75", 25'000'000, 7);  // steps of 0.25
  expect_scaled("1.75000000", 25'000'000, 7);
  expect_scaled_error("1.8", 25'000'000, DecimalError::NotAMultiple);
  expect_scaled_error("1.755", 25'000'000, DecimalError::NotAMultiple);
}

TEST(Scaled, NeverRounds) {
  expect_scaled_error("0.001", 1'000'000, DecimalError::NotAMultiple);
  expect_scaled_error("0.01000001", 1'000'000, DecimalError::NotAMultiple);
  expect_scaled_error("0.010000000", 1'000'000, DecimalError::TooManyDecimals);
  expect_scaled_error("1.x0", 1'000'000, DecimalError::Malformed);
}

TEST(Scaled, OverflowBoundary) {
  expect_scaled("92233720368547758.07", 1'000'000, INT64_MAX);
  expect_scaled_error("92233720368547758.08", 1'000'000, DecimalError::Overflow);
}

TEST(SymbolSpec, QuantityUnitIsAThousandthOfTheStep) {
  EXPECT_EQ((SymbolSpec{1, 1'000'000'000}.quantity_unit()), 1'000'000);  // 10 -> 0.01
  EXPECT_EQ((SymbolSpec{1, 10'000'000}.quantity_unit()), 10'000);        // 0.1 -> 0.0001
  EXPECT_EQ((SymbolSpec{1, 1'000}.quantity_unit()), 1);                  // 0.00001 -> 10^-8
  EXPECT_EQ((SymbolSpec{1, 100}.quantity_unit()), 1);                    // never finer than that
  EXPECT_EQ((SymbolSpec{1, 1}.quantity_unit()), 1);
}

TEST(SymbolSpec, RealBttcQuantityFits) {
  const SymbolSpec bttc{1, 100'000'000};  // BTTCUSDT: tick 0.00000001, step 1
  expect_scaled("1205980169260.0", bttc.quantity_unit(), 1'205'980'169'260'000);
}

TEST(SymbolSpec, QuantityBetweenTwoStepsFits) {
  const SymbolSpec spec{100, 1'000'000};  // LTCBTC: tick 0.000001, step 0.01
  expect_scaled("12.34500000", spec.quantity_unit(), 1'234'500);
  expect_scaled_error("12.34500100", spec.quantity_unit(), DecimalError::NotAMultiple);
}

}  // namespace
