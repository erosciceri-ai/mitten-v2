#pragma once

#include <functional>
#include <string>
#include "mitten_types.h"

namespace mitten {

class FirmwareStateMachine {
 public:
  using StateCallback = std::function<void(FirmwareState)>;

  explicit FirmwareStateMachine(StateCallback onChange = nullptr);

  FirmwareState current() const { return current_; }
  void setCallback(StateCallback cb) { onChange_ = std::move(cb); }

  bool startup(const std::function<bool(std::string&)>& prepare, std::string& errorOut);
  bool transition(FirmwareState target, const char* cause);
  void forceError();

 private:
  static bool isAllowedTransition(FirmwareState from, FirmwareState to, const char* cause);
  void emit(FirmwareState st);

  FirmwareState current_ = FirmwareState::INITIALIZING;
  StateCallback onChange_;
  bool started_ = false;
};

} // namespace mitten
