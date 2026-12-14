#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>
#include "audio_store.h"
#include "capture.h"
#include "framing.h"
#include "mitten_types.h"
#include "recognition.h"
#include "state_machine.h"
#include "sync_manager.h"

namespace mitten {

class FirmwareDispatcher {
 public:
  using EmitCallback = std::function<void(const std::string&)>;

  FirmwareDispatcher(
      EmitCallback emitCb,
      ISensorProvider* sensors,
      IProfileStorage* profileStorage,
      IAudioFS* audioFs,
      IAudioPlayer* audioPlayer);

  bool startup(uint32_t nowMs);
  void feedBytes(uint32_t nowMs, const uint8_t* data, size_t len);
  void handleRawFrame(uint32_t nowMs, const std::string& rawJson);
  void update(uint32_t nowMs);

  FirmwareState state() const { return state_.current(); }
  bool handshakeCompatible() const { return handshakeCompatible_; }
  size_t activeRequestCount() const { return activeRequestIds_.size(); }
  size_t loadedGestureCount() const { return recognizer_.count(); }
  const GestureRecognizer& recognizer() const { return recognizer_; }
  bool isAudioUploading() const { return audioActive_; }
  bool autoRecognitionEnabled() const { return autoRecognitionEnabled_; }
  void setAutoRecognitionEnabled(bool enabled) { autoRecognitionEnabled_ = enabled; }
  bool triggerManualPlay(int audioTrack, int32_t gestureId = 0);

  void enterError(const char* code, const std::string& message);

 private:
  void emit(const std::string& ndjson);
  void flushEvents();

  std::string dispatchValidRequest(uint32_t nowMs, const JsonObjectConst& req);
  std::string handleHandshake(const char* reqId, const JsonVariantConst& payload);
  std::string handleStatus(const char* reqId);
  std::string handleAudio(uint32_t nowMs, const char* reqId, const char* cmd, const JsonObjectConst& payload);
  std::string handleCaptureStart(uint32_t nowMs, const char* reqId);
  std::string functionalCommandError(const char* reqId, const char* cmd) const;

  void audioSettle(const char* cause);
  void emitCaptureProgressIfChanged();
  void updateCapture(uint32_t nowMs);

  EmitCallback emitCb_;
  ISensorProvider* sensors_;
  IAudioPlayer* audioPlayer_;

  FirmwareStateMachine state_;
  NdjsonParser parser_;
  GestureRecognizer recognizer_;
  CaptureManager capture_;
  SyncTransactionManager sync_;
  AudioStore audioStore_;

  bool handshakeCompatible_ = false;
  bool audioActive_ = false;
  bool handlingRequest_ = false;
  std::vector<std::string> pendingEvents_;
  std::set<std::string> activeRequestIds_;
  FirmwareErrorInfo currentError_{};

  uint32_t pendingSinceMs_ = 0;
  bool hasPendingFrame_ = false;

  std::string captureRequestId_;
  CapturePhase captureLastEmittedPhase_ = CapturePhase::IDLE;
  uint32_t lastCaptureSampleMs_ = 0;
  bool hasLastCaptureSample_ = false;

  uint32_t lastRecognitionMs_ = 0;
  bool hasLastRecognitionTick_ = false;
  int32_t lastRecognizedId_ = 0;
  bool hasLastRecognized_ = false;
  bool autoRecognitionEnabled_ = false; // Manual remote mode on mitten-fake branch
  int32_t candidateGestureId_ = 0;
  uint8_t candidateStreak_ = 0;
  uint8_t missStreak_ = 0;
  bool wasPlayingAudio_ = false;
  uint32_t recognitionCooldownUntilMs_ = 0;
};

} // namespace mitten
