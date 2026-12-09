#include "sensors_esp32.h"
#include "hardware_config.h"
#include <Arduino.h>
#include <Wire.h>
#include <cmath>

namespace mitten_esp32 {

double SensorsEsp32::wrapDegrees(double deg) {
  double w = std::fmod(deg + 180.0, 360.0);
  if (w < 0.0) w += 360.0;
  return w - 180.0;
}

bool SensorsEsp32::begin() {
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);

  Wire.begin(mitten_hw::I2C_SDA_PIN, mitten_hw::I2C_SCL_PIN, 100000);
  Wire.beginTransmission(mitten_hw::MPU_I2C_ADDR);
  Wire.write(0x75); // WHO_AM_I
  if (Wire.endTransmission(false) == 0 && Wire.requestFrom(mitten_hw::MPU_I2C_ADDR, (uint8_t)1) == 1) {
    uint8_t who = Wire.read();
    if (who == 0x68) {
      Wire.beginTransmission(mitten_hw::MPU_I2C_ADDR);
      Wire.write(0x6B); // PWR_MGMT_1
      Wire.write(0x00);
      Wire.endTransmission(true);

      Wire.beginTransmission(mitten_hw::MPU_I2C_ADDR);
      Wire.write(0x1B); // GYRO_CONFIG
      Wire.write(0x00);
      Wire.endTransmission(true);

      Wire.beginTransmission(mitten_hw::MPU_I2C_ADDR);
      Wire.write(0x1C); // ACCEL_CONFIG
      Wire.write(0x00);
      Wire.endTransmission(true);

      delay(50);
      mpuReady_ = true;
      dummyMpu_ = false;
      return true;
    }
  }

  mpuReady_ = false;
  dummyMpu_ = mitten_hw::ALLOW_DUMMY_MPU;
  return dummyMpu_;
}

bool SensorsEsp32::calibrate(std::string& errorOut) {
  if (!mpuReady_ && !dummyMpu_) {
    if (!begin()) {
      errorOut = "MPU6050 not detected on I2C";
      return false;
    }
  }
  mitten::SensorSample dummy{};
  return captureSample(dummy, errorOut);
}

bool SensorsEsp32::readMpuAngles(double& outX, double& outY, std::string& errorOut) {
  if (!mpuReady_) {
    if (dummyMpu_) {
      outX = 0.0;
      outY = 0.0;
      return true;
    }
    errorOut = "MPU6050 not initialized";
    return false;
  }

  Wire.beginTransmission(mitten_hw::MPU_I2C_ADDR);
  Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) {
    if (dummyMpu_) {
      outX = 0.0;
      outY = 0.0;
      return true;
    }
    errorOut = "MPU6050 I2C write failed";
    return false;
  }

  if (Wire.requestFrom(mitten_hw::MPU_I2C_ADDR, (uint8_t)6) != 6) {
    if (dummyMpu_) {
      outX = 0.0;
      outY = 0.0;
      return true;
    }
    errorOut = "Incomplete MPU6050 reading";
    return false;
  }

  int16_t ax = static_cast<int16_t>((Wire.read() << 8) | Wire.read());
  int16_t ay = static_cast<int16_t>((Wire.read() << 8) | Wire.read());
  int16_t az = static_cast<int16_t>((Wire.read() << 8) | Wire.read());

  if (ax == 0 && ay == 0 && az == 0) {
    if (dummyMpu_) {
      outX = 0.0;
      outY = 0.0;
      return true;
    }
    errorOut = "Invalid zero gravity vector";
    return false;
  }

  double rawX = std::atan2(static_cast<double>(ay), static_cast<double>(az)) * 180.0 / M_PI;
  double rawY = std::atan2(static_cast<double>(ax), static_cast<double>(az)) * 180.0 / M_PI;
  outX = wrapDegrees(rawX - mitten_hw::MPU_OFFSET_X);
  outY = wrapDegrees(rawY - mitten_hw::MPU_OFFSET_Y);
  return true;
}

bool SensorsEsp32::captureSample(mitten::SensorSample& out, std::string& errorOut) {
  for (int i = 0; i < 5; ++i) {
    int raw = analogRead(mitten_hw::FLEX_PINS[i]);
    if (raw < 0) raw = 0;
    if (raw > 4095) raw = 4095;
    out.values[i] = static_cast<double>(raw);
  }
  double mpuX = 0.0, mpuY = 0.0;
  if (!readMpuAngles(mpuX, mpuY, errorOut)) {
    return false;
  }
  out.values[5] = mpuX;
  out.values[6] = mpuY;
  return true;
}

} // namespace mitten_esp32
