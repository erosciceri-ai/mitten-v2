#pragma once

#include <ArduinoJson.h>
#include <cstdint>
#include <string>
#include <vector>
#include "mitten_config.h"
#include "mitten_types.h"

namespace mitten {

enum class CapturePhase {
  IDLE,
  PREPARING,
  RECORDING,
  PROCESSING,
  COMPLETED,
  FAILED
};

inline const char* capturePhaseToString(CapturePhase p) {
  switch (p) {
    case CapturePhase::IDLE:       return "IDLE";
    case CapturePhase::PREPARING:  return "PREPARING";
    case CapturePhase::RECORDING:  return "RECORDING";
    case CapturePhase::PROCESSING: return "PROCESSING";
    case CapturePhase::COMPLETED:  return "COMPLETED";
    case CapturePhase::FAILED:     return "FAILED";
  }
  return "IDLE";
}

struct CaptureConfig {
  size_t sampleCount = CAPTURE_DEFAULT_SAMPLE_COUNT;
  uint32_t samplingPeriodMs = CAPTURE_DEFAULT_SAMPLING_PERIOD_MS;
  uint32_t preparingDurationMs = CAPTURE_PREPARING_DURATION_MS;
  uint32_t maxCaptureDurationMs = CAPTURE_OPERATION_TIMEOUT_MS;
};

class CaptureManager {
 public:
  bool start(uint32_t nowMs, const CaptureConfig& cfg = CaptureConfig{});
  void abort();
  void update(uint32_t nowMs);
  bool processSample(uint32_t nowMs, const SensorSample& sample);

  CapturePhase phase() const { return phase_; }
  bool isActive() const { return active_; }
  const CaptureConfig& config() const { return config_; }
  size_t sampleCountCollected() const { return samples_.size(); }
  const std::string& error() const { return error_; }

  bool buildCompletedData(JsonDocument& outData) const;

 private:
  void finalize();
  void fail(const char* err);

  CapturePhase phase_ = CapturePhase::IDLE;
  bool active_ = false;
  CaptureConfig config_;
  std::vector<SensorSample> samples_;
  uint32_t startMs_ = 0;
  uint32_t phaseStartMs_ = 0;
  uint32_t recordingStartedMs_ = 0;
  uint32_t recordingFinishedMs_ = 0;
  std::string error_;
  GestureSummary computedSummary_{};
  uint32_t computedDurationMs_ = 1;
};

} // namespace mitten
