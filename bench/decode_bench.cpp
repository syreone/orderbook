// Times one JSON decoder on the recorded messages of one pair.
//   decode_bench <folder> nlohmann|simdjson <passes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

#include "common.hpp"

namespace {

using namespace orderbook;
using namespace orderbook::bench;

template <class D>
bool run(const Loaded& loaded, std::size_t passes) {
  // The concrete type, so both decoders are called the same way, without a virtual call.
  const D decoder(loaded.spec);
  DepthUpdate update;  // used again for every message, as a live client would

  // First check that this decoder reads every message like the reference.
  for (std::size_t i = 0; i < loaded.raw.updates.size(); ++i) {
    const DepthUpdate& expected = loaded.recording.updates[i];
    if (!decoder.decode(loaded.raw.updates[i], update) || update.bids != expected.bids ||
        update.asks != expected.asks || update.first_update_id != expected.first_update_id ||
        update.final_update_id != expected.final_update_id || update.symbol != expected.symbol) {
      std::fprintf(stderr, "error: update %zu is decoded differently\n", i);
      return false;
    }
  }

  Samples samples;
  samples.reserve(passes * loaded.raw.updates.size());
  std::size_t bytes = 0;
  for (std::size_t pass = 0; pass < passes; ++pass) {
    for (const std::string& text : loaded.raw.updates) {
      const std::uint64_t start = now_ns();
      const bool good = static_cast<bool>(decoder.decode(text, update));
      samples.add(now_ns() - start);
      keep(good);
      keep(update);
    }
  }
  samples.print("decode");

  const std::uint64_t start = now_ns();
  for (std::size_t pass = 0; pass < passes; ++pass) {
    for (const std::string& text : loaded.raw.updates) {
      const bool good = static_cast<bool>(decoder.decode(text, update));
      keep(good);
      keep(update);
      bytes += text.size();
    }
  }
  const double seconds = static_cast<double>(now_ns() - start) / 1e9;
  const auto messages = static_cast<double>(passes * loaded.raw.updates.size());
  print("messages_per_s", messages / seconds);
  print("mean_ns", seconds * 1e9 / messages);
  print("mb_per_s", static_cast<double>(bytes) / 1e6 / seconds);
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  const std::size_t passes = argc == 4 ? positive(argv[3]) : 0;
  const std::string_view name = argc == 4 ? argv[2] : "";
  if (passes == 0 || (name != "nlohmann" && name != "simdjson")) {
    std::printf("usage: decode_bench <folder> nlohmann|simdjson <passes>\n");
    return 2;
  }
  Loaded loaded;
  if (!load(argv[1], loaded)) return 1;
  print_timer_overhead();
  if (name == "simdjson") {
    const std::string kernel = SimdjsonDecoder::implementation();
    std::printf("# simdjson kernel: %s\n", kernel.c_str());
    return run<SimdjsonDecoder>(loaded, passes) ? 0 : 1;
  }
  return run<JsonDecoder>(loaded, passes) ? 0 : 1;
}
