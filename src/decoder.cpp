#include "orderbook/decoder.hpp"

namespace orderbook {

const char* to_string(DecodeStatus status) {
  switch (status) {
    case DecodeStatus::Ok:
      return "ok";
    case DecodeStatus::Malformed:
      return "malformed message";
    case DecodeStatus::OtherEvent:
      return "not a depth update";
    case DecodeStatus::TooManyDecimals:
      return "a number has more than 8 decimals";
    case DecodeStatus::NotAMultiple:
      return "a number is not a whole number of units";
    case DecodeStatus::Overflow:
      return "a number is too big";
  }
  return "unknown";
}

}  // namespace orderbook
