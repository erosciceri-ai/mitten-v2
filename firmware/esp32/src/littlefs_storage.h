#pragma once

#include <string>
#include <vector>
#include "mitten_types.h"

namespace mitten_esp32 {

struct WifiCredentials {
  std::string ssid;
  std::string password;
  bool valid = false;
};

struct RelayAuthData {
  std::string pairCode;
  std::string deviceToken;
};

class LittleFsStorage : public mitten::IProfileStorage {
 public:
  bool begin();

  bool loadProfile(mitten::ProfileMeta& metaOut, std::vector<mitten::GestureSlot>& slotsOut) override;
  bool stagingExists() override;
  bool beginStaging(const std::string& headerJsonLine) override;
  bool appendStagingLine(const std::string& gestureJsonLine) override;
  void removeStaging() override;
  bool promoteStagingToProfile(const mitten::ProfileMeta& meta, std::vector<mitten::GestureSlot>& slotsOut) override;

  WifiCredentials loadWifi();
  bool saveWifi(const std::string& ssid, const std::string& password);
  void forgetWifi();

  RelayAuthData loadRelay();
  bool saveRelay(const RelayAuthData& data);
  void clearRelay();

 private:
  bool readProfileFile(const char* path, mitten::ProfileMeta& metaOut, std::vector<mitten::GestureSlot>& slotsOut);
  bool parseGestureLineSummaryOnly(const std::string& rawLine, mitten::GestureSlot& slotOut);

  bool mounted_ = false;
};

} // namespace mitten_esp32
