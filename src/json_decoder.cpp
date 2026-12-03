#include <nlohmann/json.hpp>
#include <string>
#include <variant>

#include "orderbook/decimal.hpp"
#include "orderbook/decoder.hpp"

namespace orderbook {
namespace {

using Json = nlohmann::json;

// nlohmann throws when a value is read as the wrong type, and an exception must
// not be how a bad message shows up. So every value is type-checked before use.

Json parse(std::string_view text) {
  // The last argument turns parse exceptions off. A failed parse gives a value
  // that is not an object, which the callers reject.
  return Json::parse(text, nullptr, false);
}

bool read_number(const Json& value, const DecimalUnit& unit, std::int64_t& out) {
  // Binance sends numbers as strings. A bare JSON number would already have
  // gone through a float inside the library, so it is rejected.
  if (!value.is_string()) return false;
  const auto result = parse_scaled(value.get_ref<const std::string&>(), unit);
  const auto* number = std::get_if<std::int64_t>(&result);
  if (number == nullptr) return false;
  out = *number;
  return true;
}

bool read_levels(const Json& object, const char* key, const DecimalUnit& price_unit,
                 const DecimalUnit& quantity_unit, std::vector<Level>& out) {
  const auto levels = object.find(key);
  if (levels == object.end() || !levels->is_array()) return false;
  out.reserve(levels->size());
  for (const Json& entry : *levels) {
    if (!entry.is_array() || entry.size() != 2) return false;
    Level level;
    if (!read_number(entry[0], price_unit, level.price) ||
        !read_number(entry[1], quantity_unit, level.quantity)) {
      return false;
    }
    out.push_back(level);
  }
  return true;
}

// A missing id is fine, an id of the wrong type is not.
bool read_optional_id(const Json& object, const char* key, std::optional<std::uint64_t>& out) {
  const auto id = object.find(key);
  if (id == object.end()) return true;
  if (!id->is_number_unsigned()) return false;
  out = id->get<std::uint64_t>();
  return true;
}

bool read_string(const Json& object, const char* key, std::string& out) {
  const auto value = object.find(key);
  if (value == object.end() || !value->is_string()) return false;
  out = value->get_ref<const std::string&>();
  return true;
}

}  // namespace

bool JsonDecoder::decode(std::string_view json, DepthSnapshot& out) const {
  out.last_update_id.reset();
  out.bids.clear();
  out.asks.clear();

  const Json message = parse(json);
  return message.is_object() && read_optional_id(message, "lastUpdateId", out.last_update_id) &&
         read_levels(message, "bids", price_unit_, quantity_unit_, out.bids) &&
         read_levels(message, "asks", price_unit_, quantity_unit_, out.asks);
}

bool JsonDecoder::decode(std::string_view json, DepthUpdate& out) const {
  out.first_update_id.reset();
  out.final_update_id.reset();
  out.symbol.clear();
  out.bids.clear();
  out.asks.clear();

  const Json message = parse(json);
  std::string event;
  return message.is_object() && read_string(message, "e", event) && event == "depthUpdate" &&
         read_string(message, "s", out.symbol) &&
         read_optional_id(message, "U", out.first_update_id) &&
         read_optional_id(message, "u", out.final_update_id) &&
         read_levels(message, "b", price_unit_, quantity_unit_, out.bids) &&
         read_levels(message, "a", price_unit_, quantity_unit_, out.asks);
}

}  // namespace orderbook
