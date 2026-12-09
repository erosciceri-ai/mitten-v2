#include "recognition.h"
#include "envelopes.h"
#include <ArduinoJson.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace mitten {

void GestureRecognizer::loadProfile(const std::vector<GestureSlot>& gestures) {
  gestures_ = gestures;
}

void GestureRecognizer::clear() {
  gestures_.clear();
}

RecognitionResult GestureRecognizer::recognize(const SensorSample& sample) const {
  RecognitionResult none;
  for (int i = 0; i < 7; ++i) {
    if (!std::isfinite(sample.values[i])) return none;
  }

  const GestureSlot* best = nullptr;
  double bestScore = std::numeric_limits<double>::infinity();

  for (const auto& g : gestures_) {
    double score = 0.0;
    for (int i = 0; i < 7; ++i) {
      double lo = g.summary.min[i];
      double hi = g.summary.max[i];
      double center = (lo + hi) * 0.5;
      double floorDenom = (i < 5) ? 400.0 : 20.0;
      double denom = std::max(hi - lo, floorDenom);
      score += std::fabs(sample.values[i] - center) / denom;
    }
    if (score < bestScore) {
      bestScore = score;
      best = &g;
    }
  }

  if (!best || bestScore > 2.0) {
    return none;
  }

  RecognitionResult res;
  res.matched = true;
  res.gestureId = best->id;
  res.audioTrack = best->audioTrack;
  res.confidence = std::max(0.0, 1.0 - bestScore / 2.0);
  return res;
}

std::string GestureRecognizer::toEvent(const RecognitionResult& result) const {
  if (!result.matched) return std::string();
  JsonDocument data;
  data["gestureId"] = result.gestureId;
  data["audioTrack"] = result.audioTrack;
  return buildEventEnvelope("recognition.detected", data);
}

} // namespace mitten
