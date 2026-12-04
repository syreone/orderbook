#include "orderbook/recording.hpp"

#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <utility>
#include <variant>

#include "orderbook/decimal.hpp"

namespace orderbook {
namespace {

using Json = nlohmann::json;

bool read_file(const std::filesystem::path& path, std::string& out) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  return !file.bad();
}

// Finds one value in exchangeInfo's list of filters. A step of 0 means "no rule"
// (Binance filters.md, "PRICE_FILTER"). Then we don't know the unit, so it is an error.
bool read_step(const Json& filters, const char* type, const char* key, std::int64_t& out) {
  for (const Json& filter : filters) {
    if (!filter.is_object()) return false;
    const auto name = filter.find("filterType");
    if (name == filter.end() || *name != type) continue;
    const auto step = filter.find(key);
    if (step == filter.end() || !step->is_string()) return false;
    const auto result = parse_decimal(step->get_ref<const std::string&>());
    const auto* number = std::get_if<std::int64_t>(&result);
    if (number == nullptr || *number == 0) return false;
    out = *number;
    return true;
  }
  return false;
}

}  // namespace

std::optional<std::string> read_recording(const std::filesystem::path& folder, RawRecording& out) {
  out = RawRecording{};
  if (!read_file(folder / "snapshot.json", out.snapshot)) return "can't read snapshot.json";

  std::ifstream updates(folder / "updates.jsonl", std::ios::binary);
  if (!updates) return "can't read updates.jsonl";
  for (std::string line; std::getline(updates, line);) out.updates.push_back(std::move(line));
  if (updates.bad()) return "can't read updates.jsonl";

  for (int number = 1;; ++number) {
    const auto path = folder / ("check_" + std::to_string(number) + ".json");
    if (!std::filesystem::exists(path)) break;
    std::string text;
    if (!read_file(path, text)) return "can't read " + path.filename().string();
    out.checks.push_back(std::move(text));
  }
  return std::nullopt;
}

std::optional<std::string> decode_recording(const Decoder& decoder, const RawRecording& raw,
                                            Recording& out) {
  out = Recording{};
  if (!decoder.decode(raw.snapshot, out.snapshot)) return "snapshot.json is not valid";

  out.updates.reserve(raw.updates.size());
  for (const std::string& text : raw.updates) {
    DepthUpdate& update = out.updates.emplace_back();
    const std::string line = "updates.jsonl line " + std::to_string(out.updates.size());
    if (!decoder.decode(text, update)) return line + " is not valid";
    // One file holds one pair.
    if (update.symbol != out.updates.front().symbol) return line + " is for another pair";
  }

  for (const std::string& text : raw.checks) {
    DepthSnapshot& check = out.checks.emplace_back();
    if (!decoder.decode(text, check)) {
      return "check_" + std::to_string(out.checks.size()) + ".json is not valid";
    }
  }
  return std::nullopt;
}

std::optional<std::string> read_symbol_spec(const std::filesystem::path& folder, SymbolSpec& out) {
  std::string text;
  if (!read_file(folder / "exchange_info.json", text)) {
    return "can't read the price and quantity steps from exchange_info.json";
  }
  return parse_symbol_spec(text, out);
}

std::optional<std::string> parse_symbol_spec(std::string_view exchange_info, SymbolSpec& out) {
  const char* const error = "can't read the price and quantity steps from exchange_info.json";
  // Checked step by step, because nlohmann throws when a value has the wrong type.
  const Json info = Json::parse(exchange_info, nullptr, false);
  const Json::json_pointer path("/symbols/0/filters");
  if (!info.is_object() || !info.contains(path)) return error;
  const Json& filters = info.at(path);
  SymbolSpec spec;
  if (!read_step(filters, "PRICE_FILTER", "tickSize", spec.tick_size) ||
      !read_step(filters, "LOT_SIZE", "stepSize", spec.step_size)) {
    return error;
  }
  out = spec;
  return std::nullopt;
}

std::optional<std::int64_t> parse_weight_per_minute(std::string_view exchange_info) {
  const Json info = Json::parse(exchange_info, nullptr, false);
  if (!info.is_object()) return std::nullopt;
  const auto limits = info.find("rateLimits");
  if (limits == info.end() || !limits->is_array()) return std::nullopt;
  // rest-api.md, "General Info on Limits": "The /api/v3/exchangeInfo rateLimits array
  // contains objects related to the exchange's RAW_REQUESTS, REQUEST_WEIGHT, and ORDERS
  // rate limits."
  for (const Json& limit : *limits) {
    if (!limit.is_object()) continue;
    const auto type = limit.find("rateLimitType");
    const auto interval = limit.find("interval");
    const auto number = limit.find("intervalNum");
    const auto value = limit.find("limit");
    if (type == limit.end() || interval == limit.end() || number == limit.end() ||
        value == limit.end() || !value->is_number_integer()) {
      continue;
    }
    if (*type == "REQUEST_WEIGHT" && *interval == "MINUTE" && *number == 1) {
      return value->get<std::int64_t>();
    }
  }
  return std::nullopt;
}

}  // namespace orderbook
