#pragma once

#include <WebSocketsClient.h>
#include <cstdint>
#include <deque>
#include <string>
#include "littlefs_storage.h"
#include "wifi_portal.h"

namespace mitten_esp32 {

enum class RelayState {
  IDLE,
  UNPAIRED,
  CONNECTING,
  ONLINE
};

class RelayClient {
 public:
  RelayClient(LittleFsStorage* storage, WifiPortal* wifi, const std::string& url);

  void begin();
  void update(uint32_t nowMs);

  RelayState state() const { return state_; }
  const std::string& lastError() const { return lastError_; }

  bool popInbound(std::string& outNdjsonLine);
  void enqueueOutbound(const std::string& ndjsonText);
  void setPairCode(const std::string& code);

 private:
  struct ParsedUrl {
    bool secure = true;
    std::string host;
    uint16_t port = 443;
    std::string path = "/";
    bool valid = false;
  };

  static ParsedUrl parseUrl(const std::string& url);
  void handleTextMessage(std::string&& text);
  void handleWsEvent(WStype_t type, uint8_t* payload, size_t length);
  void handleControlEvent(const std::string& msg);
  void handleWsDisconnect(const uint8_t* payload, size_t length);
  void startConnect(uint32_t nowMs);

  LittleFsStorage* storage_;
  WifiPortal* wifi_;
  ParsedUrl parsedUrl_{};
  RelayAuthData auth_{};

  WebSocketsClient ws_;
  RelayState state_ = RelayState::IDLE;
  std::string lastError_;

  bool wsStarted_ = false;
  bool wsConnected_ = false;
  bool wasOnline_ = false;
  int retryAttempt_ = 0;
  uint32_t nextAttemptMs_ = 0;
  uint32_t connectStartedMs_ = 0;

  bool rxFragActive_ = false;
  std::string rxFragBuf_;

  std::deque<std::string> inbox_;
  std::deque<std::string> outbox_;
};

} // namespace mitten_esp32
