#include "sync_manager.h"
#include "mitten_config.h"
#include "envelopes.h"
#include "validation.h"

namespace mitten {

SyncTransactionManager::SyncTransactionManager(IProfileStorage* storage, FirmwareStateMachine* stateMachine, EmitCallback emitCb)
    : storage_(storage), stateMachine_(stateMachine), emitCb_(std::move(emitCb)) {}

void SyncTransactionManager::loadStartupProfile() {
  committedGestures_.clear();
  activeProfile_ = ProfileMeta{};
  if (storage_) {
    storage_->removeStaging();
    ProfileMeta meta{};
    std::vector<GestureSlot> slots;
    if (storage_->loadProfile(meta, slots)) {
      activeProfile_ = meta;
      committedGestures_ = std::move(slots);
    }
  }
}

ActiveSyncInfo SyncTransactionManager::getActiveSyncInfo() const {
  ActiveSyncInfo info;
  info.syncId = syncId_;
  info.profileId = profileId_;
  info.profileRevision = profileRevision_;
  info.expectedGestureCount = expectedCount_;
  info.receivedCount = receivedCount_;
  info.nextIndex = receivedCount_;
  return info;
}

SyncResponse SyncTransactionManager::makeErr(const char* code, const std::string& msg) {
  SyncResponse r;
  r.ok = false;
  r.errorCode = code;
  r.errorMessage = msg;
  return r;
}

void SyncTransactionManager::discardStaging(bool transitionToIdle) {
  if (storage_) {
    storage_->removeStaging();
  }
  active_ = false;
  syncId_.clear();
  profileId_.clear();
  profileRevision_.clear();
  expectedCount_ = 0;
  receivedCount_ = 0;
  receivedIds_.clear();
  receivedTracks_.clear();
  stagedSlots_.clear();
  if (transitionToIdle && stateMachine_ && stateMachine_->current() == FirmwareState::SYNCING) {
    stateMachine_->transition(FirmwareState::IDLE, "sync.failed");
  }
}

SyncResponse SyncTransactionManager::begin(
    uint32_t nowMs,
    const JsonVariantConst& syncIdVar,
    const JsonVariantConst& profileIdVar,
    const JsonVariantConst& profileRevVar,
    const JsonVariantConst& gestureCountVar) {
  if (!syncIdVar.is<const char*>() || !isValidRequestId(syncIdVar.as<const char*>()) ||
      !profileIdVar.is<const char*>() || !isValidRequestId(profileIdVar.as<const char*>()) ||
      !profileRevVar.is<const char*>() || !isValidRevision(profileRevVar.as<const char*>()) ||
      gestureCountVar.is<bool>() || !gestureCountVar.is<int64_t>()) {
    return makeErr(ERR_INVALID_PAYLOAD, "Invalid sync.begin payload");
  }

  int64_t count = gestureCountVar.as<int64_t>();
  if (count > static_cast<int64_t>(MAX_GESTURES)) {
    return makeErr(ERR_PROFILE_TOO_LARGE, "gestureCount exceeds max 50");
  }
  if (count < 0) {
    return makeErr(ERR_INVALID_PAYLOAD, "gestureCount must be non-negative");
  }
  if (!stateMachine_ || stateMachine_->current() != FirmwareState::IDLE) {
    return makeErr(ERR_INVALID_STATE, "sync.begin is only allowed in IDLE state");
  }
  if (!storage_ || active_) {
    return makeErr(ERR_SYNC_FAILED, "Failed to start staging transaction");
  }

  storage_->removeStaging();
  JsonDocument hdr;
  hdr["version"] = 1;
  hdr["profileId"] = profileIdVar.as<const char*>();
  hdr["profileRevision"] = profileRevVar.as<const char*>();
  hdr["expectedGestureCount"] = static_cast<int>(count);
  std::string hdrLine;
  serializeJson(hdr, hdrLine);

  if (!storage_->beginStaging(hdrLine)) {
    return makeErr(ERR_SYNC_FAILED, "Failed to start staging transaction");
  }

  active_ = true;
  syncId_ = syncIdVar.as<const char*>();
  profileId_ = profileIdVar.as<const char*>();
  profileRevision_ = profileRevVar.as<const char*>();
  expectedCount_ = static_cast<int>(count);
  receivedCount_ = 0;
  lastActivityMs_ = nowMs;
  receivedIds_.clear();
  receivedTracks_.clear();
  stagedSlots_.clear();
  stagedSlots_.reserve(static_cast<size_t>(expectedCount_));

  stateMachine_->transition(FirmwareState::SYNCING, "sync.begin");

  SyncResponse ok;
  ok.ok = true;
  ok.result["ok"] = true;
  ok.result["accepted"] = true;
  ok.result["syncId"] = syncId_;
  ok.result["expectedGestureCount"] = expectedCount_;
  ok.result["receivedCount"] = 0;
  ok.result["nextIndex"] = 0;
  ok.result["idleTimeoutMs"] = SYNC_IDLE_TIMEOUT_MS;
  return ok;
}

SyncResponse SyncTransactionManager::gesture(
    uint32_t nowMs,
    const JsonVariantConst& syncIdVar,
    const JsonVariantConst& indexVar,
    const JsonVariantConst& gestureVar) {
  if (!active_) {
    return makeErr(ERR_SYNC_NOT_ACTIVE, "No active sync transaction");
  }
  if (!syncIdVar.is<const char*>() || syncId_ != syncIdVar.as<const char*>()) {
    return makeErr(ERR_SYNC_ID_MISMATCH, "Sync ID does not match active transaction");
  }
  if (indexVar.is<bool>() || !indexVar.is<int64_t>() || indexVar.as<int64_t>() < 0) {
    return makeErr(ERR_INVALID_PAYLOAD, "index must be a non-negative integer");
  }

  int64_t index = indexVar.as<int64_t>();
  if (index != receivedCount_ || receivedCount_ >= expectedCount_) {
    discardStaging(true);
    return makeErr(ERR_SYNC_SEQUENCE_INVALID, "Gesture index out of sequence");
  }

  if (!gestureVar.is<JsonObjectConst>()) {
    discardStaging(true);
    return makeErr(ERR_GESTURE_INVALID, "Gesture must be an object");
  }

  std::vector<std::string> errors;
  GestureSlot slot{};
  if (!validateGesture(gestureVar.as<JsonObjectConst>(), errors, &slot)) {
    discardStaging(true);
    std::string joined;
    for (size_t i = 0; i < errors.size(); ++i) {
      if (i) joined += "; ";
      joined += errors[i];
    }
    return makeErr(ERR_GESTURE_INVALID, joined.empty() ? "Invalid gesture" : joined);
  }

  if (receivedIds_.count(slot.id)) {
    discardStaging(true);
    return makeErr(ERR_DUPLICATE_GESTURE_ID, "Duplicate gesture ID");
  }
  if (receivedTracks_.count(slot.audioTrack)) {
    discardStaging(true);
    return makeErr(ERR_GESTURE_INVALID, "Duplicate audioTrack");
  }

  std::string line;
  serializeJson(gestureVar, line);
  if (!storage_->appendStagingLine(line)) {
    discardStaging(true);
    return makeErr(ERR_STORAGE_ERROR, "Failed to write staging file");
  }

  receivedCount_ += 1;
  receivedIds_.insert(slot.id);
  receivedTracks_.insert(slot.audioTrack);
  stagedSlots_.push_back(slot);
  lastActivityMs_ = nowMs;

  SyncResponse ok;
  ok.ok = true;
  ok.result["ok"] = true;
  ok.result["syncId"] = syncId_;
  ok.result["receivedCount"] = receivedCount_;
  ok.result["nextIndex"] = receivedCount_;
  return ok;
}

SyncResponse SyncTransactionManager::commit(const JsonVariantConst& syncIdVar) {
  if (!active_) {
    return makeErr(ERR_SYNC_NOT_ACTIVE, "No active sync transaction");
  }
  if (!syncIdVar.is<const char*>() || syncId_ != syncIdVar.as<const char*>()) {
    return makeErr(ERR_SYNC_ID_MISMATCH, "Sync ID does not match active transaction");
  }
  if (receivedCount_ != expectedCount_) {
    discardStaging(true);
    return makeErr(ERR_SYNC_INCOMPLETE, "Sync incomplete");
  }

  ProfileMeta nextMeta;
  nextMeta.profileId = profileId_;
  nextMeta.profileRevision = profileRevision_;
  nextMeta.gestureCount = expectedCount_;
  nextMeta.valid = true;

  std::vector<GestureSlot> committed;
  if (!storage_->promoteStagingToProfile(nextMeta, committed)) {
    discardStaging(true);
    return makeErr(ERR_STORAGE_ERROR, "Failed to promote profile");
  }
  if (committed.empty() && !stagedSlots_.empty()) {
    committed = stagedSlots_;
  }

  std::string committedSyncId = syncId_;
  activeProfile_ = nextMeta;
  committedGestures_ = std::move(committed);
  discardStaging(false);
  stateMachine_->transition(FirmwareState::IDLE, "sync.commit");

  SyncResponse ok;
  ok.ok = true;
  ok.result["ok"] = true;
  ok.result["committed"] = true;
  ok.result["syncId"] = committedSyncId;
  JsonObject ap = ok.result["activeProfile"].to<JsonObject>();
  ap["profileId"] = activeProfile_.profileId;
  ap["profileRevision"] = activeProfile_.profileRevision;
  ap["gestureCount"] = activeProfile_.gestureCount;
  return ok;
}

SyncResponse SyncTransactionManager::abort(const JsonVariantConst& syncIdVar) {
  if (!active_) {
    return makeErr(ERR_SYNC_NOT_ACTIVE, "No active sync transaction");
  }
  if (!syncIdVar.is<const char*>() || syncId_ != syncIdVar.as<const char*>()) {
    return makeErr(ERR_SYNC_ID_MISMATCH, "Sync ID does not match active transaction");
  }

  std::string abortedId = syncId_;
  discardStaging(false);
  stateMachine_->transition(FirmwareState::IDLE, "sync.abort");

  SyncResponse ok;
  ok.ok = true;
  ok.result["ok"] = true;
  ok.result["aborted"] = true;
  ok.result["syncId"] = abortedId;
  return ok;
}

void SyncTransactionManager::checkTimeout(uint32_t nowMs) {
  if (!active_ || !stateMachine_ || stateMachine_->current() != FirmwareState::SYNCING) return;
  if (nowMs - lastActivityMs_ >= SYNC_IDLE_TIMEOUT_MS) {
    std::string expiredId = syncId_;
    if (emitCb_) {
      JsonDocument data;
      data["syncId"] = expiredId;
      JsonObject err = data["error"].to<JsonObject>();
      err["code"] = ERR_SYNC_TIMEOUT;
      err["message"] = "Synchronization timed out";
      emitCb_(buildEventEnvelope("sync.failed", data));
    }
    discardStaging(true);
  }
}

} // namespace mitten
