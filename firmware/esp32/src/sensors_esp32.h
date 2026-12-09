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
  bool readMpuAngles(double& outX, double& outY, std::string& errorOut);

  bool mpuReady_ = false;
  bool dummyMpu_ = false;
};

} // namespace mitten_esp32
