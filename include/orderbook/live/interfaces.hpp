#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

// What the live client needs from the outside world. Each is an interface so that the tests
// can replace the network and the clock (tests/live_test.cpp). CI never connects to Binance.
namespace orderbook::live {

using SteadyTime = std::chrono::steady_clock::time_point;

class Clock {
 public:
  virtual ~Clock() = default;
  virtual SteadyTime now() const = 0;
};

class SteadyClock final : public Clock {
 public:
  SteadyTime now() const override { return std::chrono::steady_clock::now(); }
};

// One thing that happened on the WebSocket connection.
enum class FrameType : std::uint8_t {
  Open,     // the connection is up
  Message,  // a text message: `text` holds it
  Ping,     // the server's ping; the transport has already answered it with a pong
  Pong,
  Close,  // the connection is gone; `text` may hold the reason
  Error,  // connecting or reading failed; `text` may hold the reason
};

struct Frame {
  FrameType type = FrameType::Message;
  std::string_view text;
};

// A WebSocket connection. Frames go to the handler on the transport's own thread, one at a
// time. That thread is the only one that touches the book (docs/decisions.md, decision 21).
class Transport {
 public:
  using Handler = std::function<void(const Frame&)>;

  virtual ~Transport() = default;
  virtual void set_handler(Handler handler) = 0;
  // Starts connecting and returns at once. It must not reconnect by itself: reconnecting,
  // with backoff and a full resync, is the client's job.
  virtual void start(const std::string& url) = 0;
  // Closes the connection and waits until the handler is no longer running. No frames arrive
  // after it returns. Must not be called from the handler.
  virtual void stop() = 0;
};

struct HttpResult {
  int status = 0;  // the HTTP status, or 0 if there was no answer
  std::string body;
  std::string error;  // why there was no answer
  // rest-api.md, "HTTP Return Codes": "A Retry-After header is sent with a 418 or 429
  // responses and will give the number of seconds required to wait".
  std::optional<std::chrono::seconds> retry_after;
  // "X-MBX-USED-WEIGHT-(intervalNum)(intervalLetter)", here the one for 1 minute.
  std::optional<std::int64_t> used_weight;
};

// A blocking HTTPS GET.
class Http {
 public:
  virtual ~Http() = default;
  virtual HttpResult get(const std::string& url) = 0;
};

}  // namespace orderbook::live
