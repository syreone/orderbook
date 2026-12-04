#include "orderbook/live/ix_transport.hpp"

#include <ixwebsocket/IXHttpClient.h>
#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>

#include <charconv>
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <utility>

namespace orderbook::live {
namespace {

FrameType frame_type(ix::WebSocketMessageType type) {
  switch (type) {
    case ix::WebSocketMessageType::Message:
    case ix::WebSocketMessageType::Fragment:
      return FrameType::Message;
    case ix::WebSocketMessageType::Open:
      return FrameType::Open;
    case ix::WebSocketMessageType::Close:
      return FrameType::Close;
    case ix::WebSocketMessageType::Error:
      return FrameType::Error;
    case ix::WebSocketMessageType::Ping:
      return FrameType::Ping;
    case ix::WebSocketMessageType::Pong:
      return FrameType::Pong;
  }
  return FrameType::Error;
}

template <class T>
std::optional<T> header_number(const ix::WebSocketHttpHeaders& headers, const char* name) {
  const auto found = headers.find(name);  // the map ignores case
  if (found == headers.end()) return std::nullopt;
  T value{};
  const std::string& text = found->second;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
  return value;
}

}  // namespace

IxTransport::IxTransport() { ix::initNetSystem(); }

IxTransport::~IxTransport() { stop(); }

void IxTransport::set_handler(Handler handler) { handler_ = std::move(handler); }

void IxTransport::start(const std::string& url) {
  stop();
  socket_ = std::make_unique<ix::WebSocket>();
  socket_->setUrl(url);
  // Reconnecting is the client's job: it must resync after every new connection.
  socket_->disableAutomaticReconnection();
  // web-socket-streams.md, "General WSS information": "The WebSocket server will send a ping
  // frame every 20 seconds." IXWebSocket answers pings with a pong by itself (enablePong is the
  // default), so we send no pings of our own.
  socket_->setOnMessageCallback([this](const ix::WebSocketMessagePtr& message) {
    const FrameType type = frame_type(message->type);
    if (type == FrameType::Close) {
      std::fprintf(stderr, "connection closed: %u %s\n", message->closeInfo.code,
                   message->closeInfo.reason.c_str());
    } else if (type == FrameType::Error) {
      std::fprintf(stderr, "connection error: %s (HTTP %d)\n", message->errorInfo.reason.c_str(),
                   message->errorInfo.http_status);
    }
    const std::string_view text =
        type == FrameType::Close   ? std::string_view(message->closeInfo.reason)
        : type == FrameType::Error ? std::string_view(message->errorInfo.reason)
                                   : std::string_view(message->str);
    handler_(Frame{type, text});
  });
  socket_->start();
}

void IxTransport::stop() {
  if (!socket_) return;
  socket_->stop();  // joins the socket's thread
  socket_.reset();
}

HttpResult IxHttp::get(const std::string& url) {
  ix::HttpClient client;
  ix::HttpRequestArgsPtr args = client.createRequest();
  args->connectTimeout = 5;    // seconds
  args->transferTimeout = 15;  // a snapshot of 5000 levels a side is a few hundred KB
  const ix::HttpResponsePtr response = client.get(url, args);

  HttpResult result;
  if (response->errorCode != ix::HttpErrorCode::Ok) {
    result.error = response->errorMsg;
    return result;
  }
  result.status = response->statusCode;
  result.body = std::move(response->body);
  if (const auto wait = header_number<std::int64_t>(response->headers, "Retry-After")) {
    result.retry_after = std::chrono::seconds(*wait);
  }
  result.used_weight = header_number<std::int64_t>(response->headers, "X-MBX-USED-WEIGHT-1M");
  return result;
}

}  // namespace orderbook::live
