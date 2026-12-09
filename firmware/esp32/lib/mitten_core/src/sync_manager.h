#pragma once

#include <ArduinoJson.h>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>
#include "mitten_types.h"
#include "state_machine.h"

namespace mitten {

struct SyncResponse {
  bool ok = false;
  std::string errorCode;
  std::string errorMessage;
  JsonDocument result;
};

class SyncTransactionManager {
 public:
  using EmitCallback = std::function<void(const std::string&)>;

  SyncTransactionManager(IProfileStorage* storage, FirmwareStateMachine* stateMachine, EmitCallback emitCb = nullptr);

  void loadStartupProfile();
  bool hasActiveProfile() const { return activeProfile_.valid; }
  const ProfileMeta& activeProfile() const { return activeProfile_; }
  const std::vector<GestureSlot>& committedGestures() const { return committedGestures_; }

  bool isActive() const { return active_; }
  ActiveSyncInfo getActiveSyncInfo() const;

  SyncResponse begin(uint32_t nowMs, const JsonVariantConst& syncId, const JsonVariantConst& profileId,
                     const JsonVariantConst& profileRevision, const JsonVariantConst& gestureCount);
  SyncResponse gesture(uint32_t nowMs, const JsonVariantConst& syncId, const JsonVariantConst& index,
                       const JsonVariantConst& gestureVar);
  SyncResponse commit(const JsonVariantConst& syncId);
  SyncResponse abort(const JsonVariantConst& syncId);
  void checkTimeout(uint32_t nowMs);

 private:
  void discardStaging(bool transitionToIdle);
  static SyncResponse makeErr(const char* code, const std::string& msg);

  IProfileStorage* storage_;
  FirmwareStateMachine* stateMachine_;
  EmitCallback emitCb_;

  ProfileMeta activeProfile_{};
  std::vector<GestureSlot> committedGestures_;

  bool active_ = false;
  std::string syncId_;
  std::string profileId_;
  std::string profileRevision_;
  int expectedCount_ = 0;
  int receivedCount_ = 0;
  uint32_t lastActivityMs_ = 0;
  std::set<int32_t> receivedIds_;
  std::set<int> receivedTracks_;
  std::vector<GestureSlot> stagedSlots_;
};

} // namespace mitten
