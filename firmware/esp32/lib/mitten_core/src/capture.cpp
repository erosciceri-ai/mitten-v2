#include "capture.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace mitten {

bool CaptureManager::start(uint32_t nowMs, const CaptureConfig& cfg) {
  if (phase_ != CapturePhase::IDLE) return false;
  config_ = cfg;
  samples_.clear();
  samples_.reserve(cfg.sampleCount);
  startMs_ = nowMs;
  phaseStartMs_ = nowMs;
  recordingStartedMs_ = nowMs;
  recordingFinishedMs_ = nowMs;
  phase_ = CapturePhase::PREPARING;
  active_ = true;
  error_.clear();
  return true;
}

void CaptureManager::abort() {
  phase_ = CapturePhase::IDLE;
  active_ = false;
  samples_.clear();
  error_.clear();
}

void CaptureManager::update(uint32_t nowMs) {
  if (!active_) return;
  if (nowMs - startMs_ > config_.maxCaptureDurationMs) {
    fail("CAPTURE_TIMEOUT");
    return;
  }
  if (phase_ == CapturePhase::PREPARING) {
    if (nowMs - phaseStartMs_ >= config_.preparingDurationMs) {
      recordingStartedMs_ = nowMs;
      phase_ = CapturePhase::RECORDING;
      phaseStartMs_ = nowMs;
    }
  } else if (phase_ == CapturePhase::PROCESSING) {
    finalize();
  }
}

bool CaptureManager::processSample(uint32_t nowMs, const SensorSample& rawSample) {
  if (phase_ != CapturePhase::RECORDING) return false;
  SensorSample cleaned{};
  for (int i = 0; i < 5; ++i) {
    long v = std::lround(rawSample.values[i]);
    if (v < FLEX_VALUE_MIN) v = FLEX_VALUE_MIN;
    if (v > FLEX_VALUE_MAX) v = FLEX_VALUE_MAX;
    cleaned.values[i] = static_cast<double>(v);
  }
  for (int i = 5; i < 7; ++i) {
    double v = std::round(rawSample.values[i] * 1000.0) / 1000.0;
    if (v >= 180.0) v = 179.999;
    if (v < -180.0) v = -180.0;
    cleaned.values[i] = v;
  }

  recordingFinishedMs_ = nowMs;
  samples_.push_back(cleaned);
  if (samples_.size() >= config_.sampleCount) {
    phase_ = CapturePhase::PROCESSING;
    phaseStartMs_ = nowMs;
  }
  return true;
}

void CaptureManager::finalize() {
  if (samples_.empty()) {
    fail("NO_SAMPLES");
    return;
  }

  double mins[7], maxs[7], sums[7];
  for (int d = 0; d < 7; ++d) {
    mins[d] = std::numeric_limits<double>::infinity();
    maxs[d] = -std::numeric_limits<double>::infinity();
    sums[d] = 0.0;
  }
  for (const auto& s : samples_) {
    for (int d = 0; d < 7; ++d) {
      if (s.values[d] < mins[d]) mins[d] = s.values[d];
      if (s.values[d] > maxs[d]) maxs[d] = s.values[d];
      sums[d] += s.values[d];
    }
  }

  const double n = static_cast<double>(samples_.size());
  for (int d = 0; d < 7; ++d) {
    computedSummary_.min[d] = mins[d];
    computedSummary_.max[d] = maxs[d];
    double m = sums[d] / n;
    if (m < mins[d]) m = mins[d];
    if (m > maxs[d]) m = maxs[d];
    computedSummary_.mean[d] = std::round(m * 10000.0) / 10000.0;
    if (computedSummary_.mean[d] < computedSummary_.min[d]) computedSummary_.mean[d] = computedSummary_.min[d];
    if (computedSummary_.mean[d] > computedSummary_.max[d]) computedSummary_.mean[d] = computedSummary_.max[d];
  }

  uint32_t elapsed = recordingFinishedMs_ - recordingStartedMs_;
  computedDurationMs_ = elapsed > 0 ? elapsed : 1;
  phase_ = CapturePhase::COMPLETED;
  active_ = false;
}

void CaptureManager::fail(const char* err) {
  phase_ = CapturePhase::FAILED;
  active_ = false;
  error_ = err ? err : "CAPTURE_FAILED";
}

bool CaptureManager::buildCompletedData(JsonDocument& outData) const {
  if (phase_ != CapturePhase::COMPLETED || samples_.empty()) return false;
  outData.clear();
  outData["version"] = 1;
  outData["dimensions"] = 7;

  JsonArray dimOrder = outData["dimensionOrder"].to<JsonArray>();
  dimOrder.add("flex1");
  dimOrder.add("flex2");
  dimOrder.add("flex3");
  dimOrder.add("flex4");
  dimOrder.add("flex5");
  dimOrder.add("mpuX");
  dimOrder.add("mpuY");

  JsonArray arr = outData["samples"].to<JsonArray>();
  for (const auto& s : samples_) {
    JsonArray row = arr.add<JsonArray>();
    for (int d = 0; d < 5; ++d) {
      row.add(static_cast<int>(s.values[d]));
    }
    row.add(s.values[5]);
    row.add(s.values[6]);
  }

  JsonObject sum = outData["summary"].to<JsonObject>();
  JsonArray minArr = sum["min"].to<JsonArray>();
  JsonArray maxArr = sum["max"].to<JsonArray>();
  JsonArray meanArr = sum["mean"].to<JsonArray>();
  for (int d = 0; d < 7; ++d) {
    if (d < 5) {
      minArr.add(static_cast<int>(computedSummary_.min[d]));
      maxArr.add(static_cast<int>(computedSummary_.max[d]));
    } else {
      minArr.add(computedSummary_.min[d]);
      maxArr.add(computedSummary_.max[d]);
    }
    meanArr.add(computedSummary_.mean[d]);
  }

  outData["sampleCount"] = samples_.size();
  outData["captureDurationMs"] = computedDurationMs_;
  outData["samplingPeriodMs"] = config_.samplingPeriodMs;
  JsonObject units = outData["units"].to<JsonObject>();
  units["flex"] = "adc12";
  units["mpu"] = "degrees";
  return true;
}

} // namespace mitten
