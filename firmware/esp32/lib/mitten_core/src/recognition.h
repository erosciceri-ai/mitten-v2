#pragma once

#include <string>
#include <vector>
#include "mitten_types.h"

namespace mitten {

struct RecognitionResult {
  int32_t gestureId = 0;
  double confidence = 0.0;
  int audioTrack = 0;
  bool matched = false;
};

class GestureRecognizer {
 public:
  void loadProfile(const std::vector<GestureSlot>& gestures);
  void clear();
  size_t count() const { return gestures_.size(); }
  const std::vector<GestureSlot>& gestures() const { return gestures_; }

  RecognitionResult recognize(const SensorSample& sample) const;
  std::string toEvent(const RecognitionResult& result) const;
  double channelWeight(int dim) const { return (dim >= 0 && dim < 7) ? weights_[dim] : 0.0; }
  double channelFloor(int dim) const { return (dim >= 0 && dim < 7) ? channelFloors_[dim] : 0.0; }

 private:
  void recomputeChannelWeights();
  static double angularDiff(double a, double b);

  std::vector<GestureSlot> gestures_;
  double weights_[7] = {1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0};
  double channelFloors_[7] = {160.0, 160.0, 160.0, 160.0, 160.0, 25.0, 25.0};
  double totalWeight_ = 7.0;
};

} // namespace mitten
