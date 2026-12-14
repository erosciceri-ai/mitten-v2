#include "sensors_esp32.h"
#include "hardware_config.h"
#include <Arduino.h>
#include <Wire.h>
#include <algorithm>
#include <cmath>

namespace mitten_esp32 {

namespace {
constexpr int FLEX_BURST_SAMPLES = 7;
constexpr double FLEX_EMA_ALPHA = 0.45;
constexpr int MPU_BURST_SAMPLES = 3;
constexpr double MPU_EMA_ALPHA = 0.35;
constexpr int MPU_MAX_TRANSIENT_ERRORS = 5;
} // namespace

double SensorsEsp32::wrapDegrees(double deg) {
  double w = std::fmod(deg + 180.0, 360.0);
  if (w < 0.0) w += 360.0;
  return w - 180.0;
}

bool SensorsEsp32::begin() {
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);
  for (int i = 0; i < 5; ++i) {
    flexFilterInit_[i] = false;
    flexEma_[i] = 0.0;
  }
  mpuFilterInit_ = false;
  mpuEmaX_ = 0.0;
  mpuEmaY_ = 0.0;
  mpuConsecutiveErrors_ = 0;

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

      // Enable hardware DLPF (~10 Hz bandwidth) to suppress speaker/hand vibrations
      Wire.beginTransmission(mitten_hw::MPU_I2C_ADDR);
      Wire.write(0x1A); // CONFIG (DLPF_CFG = 5 -> 10 Hz accel / 10 Hz gyro)
      Wire.write(0x05);
      Wire.endTransmission(true);

      Wire.beginTransmission(mitten_hw::MPU_I2C_ADDR);
      Wire.write(0x1B); // GYRO_CONFIG
      Wire.write(0x00);
      Wire.endTransmission(true);

      Wire.beginTransmission(mitten_hw::MPU_I2C_ADDR);
      Wire.write(0x1C); // ACCEL_CONFIG (±2g)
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
  for (int i = 0; i < 5; ++i) {
    flexFilterInit_[i] = false;
  }
  mpuFilterInit_ = false;
  mpuConsecutiveErrors_ = 0;
  if (!mpuReady_ && !dummyMpu_) {
    if (!begin()) {
      errorOut = "MPU6050 not detected on I2C";
      return false;
    }
  }
  mitten::SensorSample dummy{};
  return captureSample(dummy, errorOut);
}

double SensorsEsp32::readFlexFiltered(int index) {
  const int pin = mitten_hw::FLEX_PINS[index];
  // Throwaway read to settle ESP32 ADC mux capacitor and reduce channel crosstalk
  (void)analogRead(pin);
  delayMicroseconds(40);

  int samples[FLEX_BURST_SAMPLES];
  for (int k = 0; k < FLEX_BURST_SAMPLES; ++k) {
    int raw = analogRead(pin);
    if (raw < 0) raw = 0;
    if (raw > 4095) raw = 4095;
    samples[k] = raw;
    if (k + 1 < FLEX_BURST_SAMPLES) delayMicroseconds(40);
  }

  std::sort(samples, samples + FLEX_BURST_SAMPLES);
  // Trimmed median (average of middle 3 of 7) rejects single-sample EMI/contact spikes
  double median = static_cast<double>(samples[2] + samples[3] + samples[4]) / 3.0;

  if (!flexFilterInit_[index]) {
    flexEma_[index] = median;
    flexFilterInit_[index] = true;
  } else {
    flexEma_[index] = flexEma_[index] + FLEX_EMA_ALPHA * (median - flexEma_[index]);
  }

  double clamped = flexEma_[index];
  if (clamped < 0.0) clamped = 0.0;
  if (clamped > 4095.0) clamped = 4095.0;
  return std::round(clamped);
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

  double sumAx = 0.0;
  double sumAy = 0.0;
  double sumAz = 0.0;
  int validReads = 0;

  for (int k = 0; k < MPU_BURST_SAMPLES; ++k) {
    Wire.beginTransmission(mitten_hw::MPU_I2C_ADDR);
    Wire.write(0x3B);
    if (Wire.endTransmission(false) == 0 &&
        Wire.requestFrom(mitten_hw::MPU_I2C_ADDR, (uint8_t)6) == 6) {
      int16_t ax = static_cast<int16_t>((Wire.read() << 8) | Wire.read());
      int16_t ay = static_cast<int16_t>((Wire.read() << 8) | Wire.read());
      int16_t az = static_cast<int16_t>((Wire.read() << 8) | Wire.read());
      if (!(ax == 0 && ay == 0 && az == 0)) {
        sumAx += static_cast<double>(ax);
        sumAy += static_cast<double>(ay);
        sumAz += static_cast<double>(az);
        validReads++;
      }
    }
    if (k + 1 < MPU_BURST_SAMPLES) delayMicroseconds(250);
  }

  if (validReads == 0) {
    mpuConsecutiveErrors_++;
    if (mpuFilterInit_ && mpuConsecutiveErrors_ <= MPU_MAX_TRANSIENT_ERRORS) {
      // Absorb transient I2C bumps without crashing into ERROR state
      outX = mpuEmaX_;
      outY = mpuEmaY_;
      return true;
    }
    if (dummyMpu_) {
      outX = 0.0;
      outY = 0.0;
      return true;
    }
    errorOut = "MPU6050 I2C reading failed";
    return false;
  }

  mpuConsecutiveErrors_ = 0;
  double ax = sumAx / static_cast<double>(validReads);
  double ay = sumAy / static_cast<double>(validReads);
  double az = sumAz / static_cast<double>(validReads);

  double rawX = wrapDegrees(std::atan2(ay, az) * 180.0 / M_PI - mitten_hw::MPU_OFFSET_X);
  double rawY = wrapDegrees(std::atan2(ax, az) * 180.0 / M_PI - mitten_hw::MPU_OFFSET_Y);

  if (!mpuFilterInit_) {
    mpuEmaX_ = rawX;
    mpuEmaY_ = rawY;
    mpuFilterInit_ = true;
  } else {
    mpuEmaX_ = wrapDegrees(mpuEmaX_ + MPU_EMA_ALPHA * wrapDegrees(rawX - mpuEmaX_));
    mpuEmaY_ = wrapDegrees(mpuEmaY_ + MPU_EMA_ALPHA * wrapDegrees(rawY - mpuEmaY_));
  }

  outX = std::round(mpuEmaX_ * 10.0) / 10.0;
  outY = std::round(mpuEmaY_ * 10.0) / 10.0;
  return true;
}

bool SensorsEsp32::captureSample(mitten::SensorSample& out, std::string& errorOut) {
  for (int i = 0; i < 5; ++i) {
    out.values[i] = readFlexFiltered(i);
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
