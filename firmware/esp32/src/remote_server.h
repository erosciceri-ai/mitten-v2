#pragma once

#include <memory>
#include <WebServer.h>
#include "dispatcher.h"
#include "wifi_portal.h"

namespace mitten_esp32 {

class RemoteServer {
 public:
  RemoteServer(WifiPortal* wifi, mitten::FirmwareDispatcher* dispatcher);
  void update();

 private:
  void start();
  void stop();
  void handleIndex();
  void handleGestures();
  void handlePlay();
  void handleMode();

  WifiPortal* wifi_;
  mitten::FirmwareDispatcher* dispatcher_;
  std::unique_ptr<WebServer> server_;
  bool running_ = false;
};

} // namespace mitten_esp32
