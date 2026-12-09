#include "state_machine.h"
#include <cstring>

namespace mitten {

FirmwareStateMachine::FirmwareStateMachine(StateCallback onChange)
    : onChange_(std::move(onChange)) {}

bool FirmwareStateMachine::isAllowedTransition(FirmwareState from, FirmwareState to, const char* cause) {
  if (!cause) return false;
  if (from == FirmwareState::INITIALIZING && to == FirmwareState::CALIBRATING &&
      std::strcmp(cause, "startup.calibrating") == 0) return true;
  if (from == FirmwareState::CALIBRATING && to == FirmwareState::IDLE &&
      std::strcmp(cause, "startup.ready") == 0) return true;
  if (from == FirmwareState::IDLE && to == FirmwareState::CAPTURING &&
      std::strcmp(cause, "capture.start") == 0) return true;
  if (from == FirmwareState::CAPTURING && to == FirmwareState::IDLE &&
      (std::strcmp(cause, "capture.completed") == 0 || std::strcmp(cause, "capture.failed") == 0)) return true;
  if (from == FirmwareState::IDLE && to == FirmwareState::SYNCING &&
      (std::strcmp(cause, "sync.begin") == 0 || std::strcmp(cause, "audio.begin") == 0)) return true;
  if (from == FirmwareState::SYNCING && to == FirmwareState::IDLE &&
      (std::strcmp(cause, "sync.commit") == 0 || std::strcmp(cause, "sync.abort") == 0 ||
       std::strcmp(cause, "sync.failed") == 0 || std::strcmp(cause, "audio.commit") == 0 ||
       std::strcmp(cause, "audio.abort") == 0 || std::strcmp(cause, "audio.failed") == 0)) return true;
  return false;
}

bool FirmwareStateMachine::startup(const std::function<bool(std::string&)>& prepare, std::string& errorOut) {
  if (started_) return false;
  started_ = true;
  emit(current_);
  transition(FirmwareState::CALIBRATING, "startup.calibrating");
  if (prepare) {
    if (!prepare(errorOut)) {
      return false;
    }
  }
  transition(FirmwareState::IDLE, "startup.ready");
  return true;
}

bool FirmwareStateMachine::transition(FirmwareState target, const char* cause) {
  if (target == current_) return false;
  if (target == FirmwareState::ERROR_STATE && current_ != FirmwareState::ERROR_STATE) {
    current_ = target;
    emit(current_);
    return true;
  }
  if (!isAllowedTransition(current_, target, cause)) {
    return false;
  }
  current_ = target;
  emit(current_);
  return true;
}

void FirmwareStateMachine::forceError() {
  if (current_ != FirmwareState::ERROR_STATE) {
    current_ = FirmwareState::ERROR_STATE;
    emit(current_);
  }
}

void FirmwareStateMachine::emit(FirmwareState st) {
  if (onChange_) onChange_(st);
}

} // namespace mitten
