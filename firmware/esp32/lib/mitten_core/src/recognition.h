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

  RecognitionResult recognize(const SensorSample& sample) const;
  std::string toEvent(const RecognitionResult& result) const;

 private:
  std::vector<GestureSlot> gestures_;
};

} // namespace mitten
