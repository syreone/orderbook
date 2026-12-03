#include "orderbook/recording.hpp"

#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <utility>
#include <variant>

#include "orderbook/decimal.hpp"

namespace orderbook {
namespace {

bool read_file(const std::filesystem::path& path, std::string& out) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  return !file.bad();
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

std::optional<std::string> read_tick_size(const std::filesystem::path& folder, Price& out) {
  const char* const error = "can't read the tick size from exchange_info.json";
  std::string text;
  if (!read_file(folder / "exchange_info.json", text)) return error;

  // Checked step by step, because nlohmann throws when a value has the wrong type.
  using Json = nlohmann::json;
  const Json info = Json::parse(text, nullptr, false);
  const Json::json_pointer path("/symbols/0/filters");
  if (!info.is_object() || !info.contains(path)) return error;
  // Binance filters.md, "PRICE_FILTER": tickSize is the step prices move in.
  for (const Json& filter : info.at(path)) {
    if (!filter.is_object()) return error;
    const auto type = filter.find("filterType");
    if (type == filter.end() || *type != "PRICE_FILTER") continue;
    const auto tick = filter.find("tickSize");
    if (tick == filter.end() || !tick->is_string()) return error;
    const auto result = parse_decimal(tick->get_ref<const std::string&>());
    const auto* number = std::get_if<std::int64_t>(&result);
    if (number == nullptr || *number == 0) return error;
    out = *number;
    return std::nullopt;
  }
  return error;
}

}  // namespace orderbook
