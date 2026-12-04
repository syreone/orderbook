#pragma once

#include <memory>
#include <string>

#include "orderbook/live/interfaces.hpp"

// The real network: IXWebSocket for the stream and its HttpClient for REST
// (docs/decisions.md, decision 20). Kept out of the tests, which use fakes.
namespace ix {
class WebSocket;
}

namespace orderbook::live {

class IxTransport final : public Transport {
 public:
  IxTransport();
  ~IxTransport() override;
  IxTransport(const IxTransport&) = delete;
  IxTransport& operator=(const IxTransport&) = delete;

  void set_handler(Handler handler) override;
  void start(const std::string& url) override;
  void stop() override;

 private:
  Handler handler_;
  // A new socket for every connection, so nothing from the old one carries over.
  std::unique_ptr<ix::WebSocket> socket_;
};

class IxHttp final : public Http {
 public:
  HttpResult get(const std::string& url) override;
};

}  // namespace orderbook::live
