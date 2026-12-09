#pragma once

#include <WebServer.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "littlefs_storage.h"

namespace mitten_esp32 {

enum class WifiState {
  OFFLINE,
  CONNECTING,
  CONNECTED,
  PROVISIONING
};

class WifiPortal {
 public:
  using PairCodeCallback = std::function<void(const std::string& code)>;

  explicit WifiPortal(LittleFsStorage* storage, PairCodeCallback onPairCode = nullptr);

  void begin();
  void update(uint32_t nowMs);

  WifiState state() const { return state_; }
  bool isConnected() const { return state_ == WifiState::CONNECTED; }
  std::string localIp() const;
  const std::string& lastError() const { return lastError_; }

 private:
  void pollButton(uint32_t nowMs);
  void startPortal(uint32_t nowMs);
  void stopPortal();
  void startConnecting(uint32_t nowMs);

  std::string buildPageHtml() const;
  void handleRoot();
  void handleSave();
  static std::string escapeHtml(const std::string& s);
  static bool isValidSsidPassword(const std::string& ssid, const std::string& pass, std::string& errOut);

  LittleFsStorage* storage_;
  PairCodeCallback onPairCode_;
  WifiState state_ = WifiState::OFFLINE;
  WifiCredentials creds_{};
  std::string lastError_;

  bool wantPortal_ = false;
  bool freshCreds_ = false;
  bool savedInPortal_ = false;
  uint32_t savedAtMs_ = 0;
  uint32_t portalStartMs_ = 0;

  bool buttonPressed_ = false;
  uint32_t buttonDownSinceMs_ = 0;

  uint32_t connectStartMs_ = 0;
  uint32_t retryUntilMs_ = 0;
  int retryAttempt_ = 0;

  std::vector<std::string> scannedNetworks_;
  std::unique_ptr<WebServer> server_;
};

} // namespace mitten_esp32
