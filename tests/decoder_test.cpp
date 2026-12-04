#include "orderbook/decoder.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "orderbook/simdjson_decoder.hpp"

namespace {

using orderbook::DecodeStatus;
using orderbook::DepthSnapshot;
using orderbook::DepthUpdate;
using orderbook::JsonDecoder;
using orderbook::Level;
using orderbook::SimdjsonDecoder;

using Levels = std::vector<Level>;

// Both units are 10^-8, so the expected numbers are easy to read.
constexpr orderbook::SymbolSpec kSpec{1, 1000};

// EXPECT_NO_THROW is there because the JSON library throws on wrong types unless
// our code checks them first.
template <class Decoder, class Message>
void expect_rejected(const std::string& json) {
  const Decoder decoder(kSpec);
  Message out;
  bool ok = true;
  EXPECT_NO_THROW(ok = static_cast<bool>(decoder.decode(json, out))) << json;
  EXPECT_FALSE(ok) << json;
}

const std::vector<std::string> kNotAMessage = {"",  " ",        "{",  "[]",       "null", "true",
                                               "1", "\"text\"", "{}", "{\"e\":}", "[1,2", "\xff"};

// Values that are not a list of [price, quantity] string pairs.
const std::vector<std::string> kBadLevels = {"null",
                                             "true",
                                             "1",
                                             "\"text\"",
                                             "{}",
                                             "{\"0\":[\"1\",\"2\"]}",
                                             "[null]",
                                             "[1]",
                                             "[\"1\",\"2\"]",
                                             "[{}]",
                                             "[{\"a\":\"1\",\"b\":\"2\"}]",
                                             "[[]]",
                                             "[[\"1\"]]",
                                             "[[\"1\",\"2\",\"3\"]]",
                                             "[[1,\"2\"]]",
                                             "[[\"1\",2]]",
                                             "[[1.5,\"2\"]]",
                                             "[[\"1\",null]]",
                                             "[[\"1\",true]]",
                                             "[[\"1\",{}]]",
                                             "[[\"1\",[\"2\"]]]",
                                             "[[\"\",\"2\"]]",
                                             "[[\"-1\",\"2\"]]",
                                             "[[\"1\",\"1e5\"]]",
                                             "[[\"1\",\"0.000000001\"]]",
                                             "[[\"1\",\"1205980169260.0\"]]",
                                             "[[\"1\",\"2\"],[\"3\"]]"};

const std::vector<std::string> kBadIds = {"null", "true", "\"1\"", "-1",
                                          "1.5",  "[]",   "{}",    "18446744073709551616"};

const std::vector<std::string> kBadStrings = {"null", "true", "1", "[]", "{}"};

// Both decoders must accept and reject the same messages.
template <class T>
class DecoderTest : public ::testing::Test {};
using Decoders = ::testing::Types<JsonDecoder, SimdjsonDecoder>;
TYPED_TEST_SUITE(DecoderTest, Decoders);

// web-socket-streams.md, "Diff. Depth Stream", with its comments removed.
TYPED_TEST(DecoderTest, BinanceUpdateExample) {
  const TypeParam decoder(kSpec);
  DepthUpdate out;
  ASSERT_TRUE(decoder.decode(R"({
    "e": "depthUpdate", "E": 1672515782136, "s": "BNBBTC", "U": 157, "u": 160,
    "b": [["0.0024", "10"]], "a": [["0.0026", "100"]]
  })",
                             out));
  EXPECT_EQ(out.symbol, "BNBBTC");
  EXPECT_EQ(out.first_update_id, 157U);
  EXPECT_EQ(out.final_update_id, 160U);
  EXPECT_EQ(out.bids, (Levels{{240'000, 1'000'000'000}}));
  EXPECT_EQ(out.asks, (Levels{{260'000, 10'000'000'000}}));
}

// rest-api.md, "Order book", with its comments removed.
TYPED_TEST(DecoderTest, BinanceSnapshotExample) {
  const TypeParam decoder(kSpec);
  DepthSnapshot out;
  ASSERT_TRUE(decoder.decode(R"({
    "lastUpdateId": 1027024,
    "bids": [["4.00000000", "431.00000000"]], "asks": [["4.00000200", "12.00000000"]]
  })",
                             out));
  EXPECT_EQ(out.last_update_id, 1027024U);
  EXPECT_EQ(out.bids, (Levels{{400'000'000, 43'100'000'000}}));
  EXPECT_EQ(out.asks, (Levels{{400'000'200, 1'200'000'000}}));
}

TYPED_TEST(DecoderTest, MissingIdsAndUnknownFieldsAreAccepted) {
  const TypeParam decoder(kSpec);
  DepthUpdate update;
  ASSERT_TRUE(
      decoder.decode(R"({"e":"depthUpdate","s":"X","b":[],"a":[],"new":{"x":[1]}})", update));
  EXPECT_EQ(update.first_update_id, std::nullopt);
  EXPECT_EQ(update.final_update_id, std::nullopt);

  DepthSnapshot snapshot;
  ASSERT_TRUE(decoder.decode(R"({"bids":[],"asks":[],"new":1})", snapshot));
  EXPECT_EQ(snapshot.last_update_id, std::nullopt);
}

TYPED_TEST(DecoderTest, KeepsTheLargestId) {
  const TypeParam decoder(kSpec);
  DepthSnapshot out;
  ASSERT_TRUE(decoder.decode(R"({"lastUpdateId":18446744073709551615,"bids":[],"asks":[]})", out));
  EXPECT_EQ(out.last_update_id, UINT64_MAX);
}

TYPED_TEST(DecoderTest, DecodeClearsTheOutputFirst) {
  const TypeParam decoder(kSpec);
  const DepthUpdate used_update{1, 2, "OLD", {{1, 1}}, {{2, 2}}};
  const DepthSnapshot used_snapshot{1, {{1, 1}}, {{2, 2}}};

  DepthUpdate update = used_update;
  ASSERT_TRUE(decoder.decode(R"({"e":"depthUpdate","s":"X","b":[["3","4"]],"a":[]})", update));
  EXPECT_EQ(update.first_update_id, std::nullopt);
  EXPECT_EQ(update.final_update_id, std::nullopt);
  EXPECT_EQ(update.symbol, "X");
  EXPECT_EQ(update.bids, (Levels{{300'000'000, 400'000'000}}));
  EXPECT_TRUE(update.asks.empty());

  DepthSnapshot snapshot = used_snapshot;
  ASSERT_TRUE(decoder.decode(R"({"bids":[["3","4"]],"asks":[]})", snapshot));
  EXPECT_EQ(snapshot.last_update_id, std::nullopt);
  EXPECT_EQ(snapshot.bids, (Levels{{300'000'000, 400'000'000}}));
  EXPECT_TRUE(snapshot.asks.empty());

  // Also on failure, so old levels are never mistaken for new ones.
  update = used_update;
  EXPECT_FALSE(decoder.decode("{", update));
  EXPECT_EQ(update.first_update_id, std::nullopt);
  EXPECT_EQ(update.final_update_id, std::nullopt);
  EXPECT_TRUE(update.symbol.empty() && update.bids.empty() && update.asks.empty());

  snapshot = used_snapshot;
  EXPECT_FALSE(decoder.decode("{", snapshot));
  EXPECT_EQ(snapshot.last_update_id, std::nullopt);
  EXPECT_TRUE(snapshot.bids.empty() && snapshot.asks.empty());
}

TYPED_TEST(DecoderTest, RejectsWhatIsNotAMessage) {
  for (const auto& json : kNotAMessage) {
    expect_rejected<TypeParam, DepthUpdate>(json);
    expect_rejected<TypeParam, DepthSnapshot>(json);
  }
}

// simdjson reads only what it is asked for, so these need checks of their own.
TYPED_TEST(DecoderTest, RejectsTextAfterTheMessageAndCutMessages) {
  const std::string update = R"({"e":"depthUpdate","s":"X","b":[["1","2"]],"a":[]})";
  for (const char* after : {"x", "{}", "]", ",", "\xff"}) {
    expect_rejected<TypeParam, DepthUpdate>(update + after);
  }
  for (std::size_t length = 0; length < update.size(); ++length) {
    expect_rejected<TypeParam, DepthUpdate>(update.substr(0, length));
  }
}

TYPED_TEST(DecoderTest, AcceptsKeysInAnyOrderAndTheLastDuplicate) {
  const TypeParam decoder(kSpec);
  DepthUpdate out;
  ASSERT_TRUE(decoder.decode(
      R"({"a":[],"b":[["9","9"]],"s":"X","u":7,"b":[["3","4"]],"e":"depthUpdate"})", out));
  EXPECT_EQ(out.final_update_id, 7U);
  EXPECT_EQ(out.bids, (Levels{{300'000'000, 400'000'000}}));
}

TYPED_TEST(DecoderTest, ReusesItsBufferForShorterMessages) {
  const TypeParam decoder(kSpec);
  DepthUpdate out;
  const std::string long_symbol(5000, 'L');
  ASSERT_TRUE(
      decoder.decode(R"({"e":"depthUpdate","s":")" + long_symbol + R"(","b":[],"a":[]})", out));
  EXPECT_EQ(out.symbol, long_symbol);
  ASSERT_TRUE(decoder.decode(R"({"e":"depthUpdate","s":"X","b":[],"a":[]})", out));
  EXPECT_EQ(out.symbol, "X");
}

TYPED_TEST(DecoderTest, RejectsWrongTypesInUpdates) {
  for (const auto& bad : kBadLevels) {
    expect_rejected<TypeParam, DepthUpdate>(R"({"e":"depthUpdate","s":"X","b":)" + bad +
                                            R"(,"a":[]})");
    expect_rejected<TypeParam, DepthUpdate>(R"({"e":"depthUpdate","s":"X","b":[],"a":)" + bad +
                                            "}");
  }
  for (const auto& bad : kBadIds) {
    expect_rejected<TypeParam, DepthUpdate>(R"({"e":"depthUpdate","s":"X","b":[],"a":[],"U":)" +
                                            bad + "}");
    expect_rejected<TypeParam, DepthUpdate>(R"({"e":"depthUpdate","s":"X","b":[],"a":[],"u":)" +
                                            bad + "}");
  }
  for (const auto& bad : kBadStrings) {
    expect_rejected<TypeParam, DepthUpdate>(R"({"s":"X","b":[],"a":[],"e":)" + bad + "}");
    expect_rejected<TypeParam, DepthUpdate>(R"({"e":"depthUpdate","b":[],"a":[],"s":)" + bad + "}");
  }
}

TYPED_TEST(DecoderTest, RejectsWrongTypesInSnapshots) {
  for (const auto& bad : kBadLevels) {
    expect_rejected<TypeParam, DepthSnapshot>(R"({"bids":)" + bad + R"(,"asks":[]})");
    expect_rejected<TypeParam, DepthSnapshot>(R"({"bids":[],"asks":)" + bad + "}");
  }
  for (const auto& bad : kBadIds) {
    expect_rejected<TypeParam, DepthSnapshot>(R"({"bids":[],"asks":[],"lastUpdateId":)" + bad +
                                              "}");
  }
}

TYPED_TEST(DecoderTest, RejectsMissingFieldsAndOtherEvents) {
  expect_rejected<TypeParam, DepthUpdate>(R"({"s":"X","b":[],"a":[]})");
  expect_rejected<TypeParam, DepthUpdate>(R"({"e":"depthUpdate","b":[],"a":[]})");
  expect_rejected<TypeParam, DepthUpdate>(R"({"e":"depthUpdate","s":"X","a":[]})");
  expect_rejected<TypeParam, DepthUpdate>(R"({"e":"depthUpdate","s":"X","b":[]})");
  expect_rejected<TypeParam, DepthUpdate>(R"({"e":"trade","s":"X","b":[],"a":[]})");
  expect_rejected<TypeParam, DepthSnapshot>(R"({"bids":[]})");
  expect_rejected<TypeParam, DepthSnapshot>(R"({"asks":[]})");
}

TYPED_TEST(DecoderTest, UsesTheUnitsOfThePair) {
  const TypeParam bttc(orderbook::SymbolSpec{1, 100'000'000});
  DepthSnapshot out;
  ASSERT_TRUE(bttc.decode(R"({"bids":[["0.00000030","1205980169260.0"]],"asks":[]})", out));
  EXPECT_EQ(out.bids, (Levels{{30, 1'205'980'169'260'000}}));

  const TypeParam cents(orderbook::SymbolSpec{1'000'000, 1'000'000});
  EXPECT_TRUE(cents.decode(R"({"bids":[["1.01","0.015"]],"asks":[]})", out));
  EXPECT_EQ(out.bids, (Levels{{101, 1500}}));
  EXPECT_FALSE(cents.decode(R"({"bids":[["1.015","1"]],"asks":[]})", out));
  EXPECT_FALSE(cents.decode(R"({"bids":[["1.01","0.000001"]],"asks":[]})", out));
}

// The live client stops a pair on a number error but resyncs or reconnects on other
// problems, so the kind of error matters (docs/decisions.md, decision 10).
TYPED_TEST(DecoderTest, SaysWhichErrorItHit) {
  // Ticks of 0.01, quantity units of 10^-5 (a step of 0.01, divided by 1000).
  const TypeParam decoder(orderbook::SymbolSpec{1'000'000, 1'000'000});
  const auto update = [&](const std::string& levels) {
    DepthUpdate out;
    return decoder
        .decode(R"({"e":"depthUpdate","s":"X","U":1,"u":2,"b":)" + levels + R"(,"a":[]})", out)
        .status;
  };
  const auto snapshot = [&](const std::string& levels) {
    DepthSnapshot out;
    return decoder.decode(R"({"lastUpdateId":1,"bids":[],"asks":)" + levels + "}", out).status;
  };

  EXPECT_EQ(update(R"([["1.01","2"]])"), DecodeStatus::Ok);
  EXPECT_EQ(update(R"([["1.015","2"]])"), DecodeStatus::NotAMultiple);
  EXPECT_EQ(update(R"([["1.01","0.000001"]])"), DecodeStatus::NotAMultiple);
  EXPECT_EQ(update(R"([["1.01","0.000000001"]])"), DecodeStatus::TooManyDecimals);
  EXPECT_EQ(update(R"([["1.01","99999999999999999999"]])"), DecodeStatus::Overflow);
  EXPECT_EQ(update(R"([["-1","2"]])"), DecodeStatus::Malformed);
  EXPECT_EQ(update(R"([[1,"2"]])"), DecodeStatus::Malformed);

  EXPECT_EQ(snapshot(R"([["1.01","2"]])"), DecodeStatus::Ok);
  EXPECT_EQ(snapshot(R"([["1.015","2"]])"), DecodeStatus::NotAMultiple);
  EXPECT_EQ(snapshot(R"([["1.01","0.000000001"]])"), DecodeStatus::TooManyDecimals);
  EXPECT_EQ(snapshot(R"([["99999999999999999999","2"]])"), DecodeStatus::Overflow);
  EXPECT_EQ(snapshot("[[]]"), DecodeStatus::Malformed);

  DepthUpdate out;
  EXPECT_EQ(decoder.decode("{", out).status, DecodeStatus::Malformed);
  EXPECT_EQ(decoder.decode(R"({"s":"X","b":[],"a":[]})", out).status, DecodeStatus::Malformed);
}

// web-socket-streams.md, "Server Shutdown". The client reconnects on it instead of stopping.
TYPED_TEST(DecoderTest, ReportsOtherEvents) {
  const TypeParam decoder(kSpec);
  DepthUpdate out;
  EXPECT_EQ(decoder.decode(R"({"e":"serverShutdown","E":1,"T":2})", out).status,
            DecodeStatus::OtherEvent);
  EXPECT_EQ(decoder.decode(R"({"e":"trade","s":"X","b":[],"a":[]})", out).status,
            DecodeStatus::OtherEvent);
  EXPECT_EQ(decoder.decode(R"({"e":1,"s":"X","b":[],"a":[]})", out).status,
            DecodeStatus::Malformed);
}

}  // namespace
