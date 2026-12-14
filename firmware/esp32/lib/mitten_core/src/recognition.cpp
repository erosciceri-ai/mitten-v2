#include "recognition.h"
#include "envelopes.h"
#include <ArduinoJson.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace mitten {

namespace {
constexpr double FLEX_FLOOR_MIN = 120.0;
constexpr double FLEX_FLOOR_MAX = 900.0;
constexpr double FLEX_RANGE_FRACTION = 0.25;
constexpr double FLEX_MAG_FRACTION = 0.32;
constexpr double MPU_FLOOR_DENOM = 25.0;
constexpr double RAIL_LOW_THRESHOLD = 15.0;
constexpr double RAIL_HIGH_THRESHOLD = 4080.0;
constexpr double DEAD_CHANNEL_SPREAD = 40.0;
constexpr double DEAD_CHANNEL_WEIGHT = 0.25;
constexpr double ACTIVE_CHANNEL_MAX_ERR = 1.65;
constexpr double MIN_ACCEPT_THRESHOLD = 0.95;
// Active-bend presence thresholds to prevent rest ([0,0,0,0,0]) leaking into bent-finger gestures
constexpr double FLEX_BENT_CENTER_MIN = 140.0;
constexpr double FLEX_BENT_LIVE_MIN_ABS = 55.0;
constexpr double FLEX_BENT_LIVE_MIN_RATIO = 0.30;
constexpr double FLEX_REST_HI_MAX = 60.0;
constexpr double FLEX_UNEXPECTED_BEND_MIN = 240.0;
// Temporarily ignore MPU6050 pitch/roll during recognition so gestures depend purely on flex sensors
constexpr bool IGNORE_MPU_FOR_RECOGNITION = true;
} // namespace

double GestureRecognizer::angularDiff(double a, double b) {
  double d = std::fmod(a - b + 180.0, 360.0);
  if (d < 0.0) d += 360.0;
  return std::fabs(d - 180.0);
}

void GestureRecognizer::recomputeChannelWeights() {
  for (int i = 0; i < 7; ++i) {
    weights_[i] = 1.0;
    channelFloors_[i] = (i < 5) ? FLEX_FLOOR_MIN : MPU_FLOOR_DENOM;
  }
  totalWeight_ = 7.0;
  if (gestures_.empty()) return;

  double sumW = 0.0;
  for (int i = 0; i < 5; ++i) {
    double globalMin = std::numeric_limits<double>::infinity();
    double globalMax = -std::numeric_limits<double>::infinity();
    for (const auto& g : gestures_) {
      globalMin = std::min(globalMin, g.summary.min[i]);
      globalMax = std::max(globalMax, g.summary.max[i]);
    }
    double profileRange = std::max(0.0, globalMax - globalMin);
    bool allLowRail = (globalMax <= RAIL_LOW_THRESHOLD);
    bool allHighRail = (globalMin >= RAIL_HIGH_THRESHOLD);
    bool flatRail = (allLowRail || allHighRail) && (profileRange < DEAD_CHANNEL_SPREAD);
    weights_[i] = flatRail ? DEAD_CHANNEL_WEIGHT : 1.0;
    if (flatRail) {
      channelFloors_[i] = FLEX_FLOOR_MIN;
    } else {
      double scaled = profileRange * FLEX_RANGE_FRACTION;
      channelFloors_[i] = std::max(FLEX_FLOOR_MIN, std::min(FLEX_FLOOR_MAX, scaled));
    }
    sumW += weights_[i];
  }
  if (IGNORE_MPU_FOR_RECOGNITION) {
    weights_[5] = 0.0;
    weights_[6] = 0.0;
  } else {
    weights_[5] = 1.0;
    weights_[6] = 1.0;
    sumW += 2.0;
  }
  channelFloors_[5] = MPU_FLOOR_DENOM;
  channelFloors_[6] = MPU_FLOOR_DENOM;
  totalWeight_ = sumW;
}

void GestureRecognizer::loadProfile(const std::vector<GestureSlot>& gestures) {
  gestures_ = gestures;
  recomputeChannelWeights();
}

void GestureRecognizer::clear() {
  gestures_.clear();
  for (int i = 0; i < 7; ++i) {
    weights_[i] = (IGNORE_MPU_FOR_RECOGNITION && i >= 5) ? 0.0 : 1.0;
    channelFloors_[i] = (i < 5) ? FLEX_FLOOR_MIN : MPU_FLOOR_DENOM;
  }
  totalWeight_ = IGNORE_MPU_FOR_RECOGNITION ? 5.0 : 7.0;
}

RecognitionResult GestureRecognizer::recognize(const SensorSample& sample) const {
  RecognitionResult none;
  if (gestures_.empty()) return none;
  for (int i = 0; i < 7; ++i) {
    if (!std::isfinite(sample.values[i])) return none;
  }

  const double maxPossibleWeight = IGNORE_MPU_FOR_RECOGNITION ? 5.0 : 7.0;
  const double baseScale = IGNORE_MPU_FOR_RECOGNITION ? 1.8 : 2.0;
  const double acceptThreshold = std::max(MIN_ACCEPT_THRESHOLD, baseScale * (totalWeight_ / maxPossibleWeight));

  const GestureSlot* best = nullptr;
  double bestScore = std::numeric_limits<double>::infinity();

  for (const auto& g : gestures_) {
    double score = 0.0;
    bool rejectedByChannel = false;

    for (int i = 0; i < 7; ++i) {
      if (weights_[i] <= 0.0) continue;
      double lo = g.summary.min[i];
      double hi = g.summary.max[i];
      double center = (lo + hi) * 0.5;
      double span = hi - lo;
      double diff = 0.0;

      if (i < 5) {
        if (weights_[i] >= 0.99) {
          // If the gesture bends this finger, live reading cannot be flat/relaxed
          if (center >= FLEX_BENT_CENTER_MIN) {
            double minLive = std::max(FLEX_BENT_LIVE_MIN_ABS, center * FLEX_BENT_LIVE_MIN_RATIO);
            if (sample.values[i] < minLive) {
              rejectedByChannel = true;
              break;
            }
          }
          // If the gesture keeps this finger flat at 0, a strongly bent live finger rejects it
          if (hi <= FLEX_REST_HI_MAX) {
            double maxUnexpected = std::max(FLEX_UNEXPECTED_BEND_MIN, channelFloors_[i] * 1.15);
            if (sample.values[i] >= maxUnexpected) {
              rejectedByChannel = true;
              break;
            }
          }
        }
        diff = std::fabs(sample.values[i] - center);
      } else {
        // Wrap-safe angular distance for MPU6050 roll/pitch
        if (span > 180.0) {
          center = g.summary.mean[i];
          span = MPU_FLOOR_DENOM;
        }
        diff = angularDiff(sample.values[i], center);
      }

      double floorDenom = channelFloors_[i];
      if (i < 5) {
        double magFloor = std::min(FLEX_FLOOR_MAX, std::fabs(center) * FLEX_MAG_FRACTION);
        floorDenom = std::max(floorDenom, magFloor);
      }
      double denom = std::max(span, floorDenom);
      double normErr = diff / denom;

      // Prevent a single wildly wrong active sensor from passing on dead-channel slack
      if (weights_[i] >= 0.99 && normErr > ACTIVE_CHANNEL_MAX_ERR) {
        rejectedByChannel = true;
        break;
      }

      score += weights_[i] * normErr;
    }

    if (!rejectedByChannel && score < bestScore) {
      bestScore = score;
      best = &g;
    }
  }

  if (!best || bestScore > acceptThreshold) {
    return none;
  }

  RecognitionResult res;
  res.matched = true;
  res.gestureId = best->id;
  res.audioTrack = best->audioTrack;
  res.confidence = std::max(0.0, 1.0 - bestScore / acceptThreshold);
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
