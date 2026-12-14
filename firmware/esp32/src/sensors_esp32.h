#pragma once

#include "mitten_types.h"

namespace mitten_esp32 {

class SensorsEsp32 : public mitten::ISensorProvider {
 public:
  bool begin();
  bool calibrate(std::string& errorOut) override;
  bool captureSample(mitten::SensorSample& out, std::string& errorOut) override;

  bool hasMpu() const { return mpuReady_; }

 private:
  static double wrapDegrees(double deg);
  double readFlexFiltered(int index);
  bool readMpuAngles(double& outX, double& outY, std::string& errorOut);

  bool mpuReady_ = false;
  bool dummyMpu_ = false;
  bool flexFilterInit_[5] = {false, false, false, false, false};
  double flexEma_[5] = {0.0, 0.0, 0.0, 0.0, 0.0};
  bool mpuFilterInit_ = false;
  double mpuEmaX_ = 0.0;
  double mpuEmaY_ = 0.0;
  int mpuConsecutiveErrors_ = 0;
};

} // namespace mitten_esp32
