#pragma once

#include <cstdint>

#if defined(__has_include)
#if __has_include("hardware_config.local.h")
#include "hardware_config.local.h"
#endif
#endif

namespace mitten_hw {

// Default MITTEN PCB wiring (override locally via include/hardware_config.local.h)
constexpr int FLEX_PINS[5] = {36, 34, 35, 32, 33};

constexpr int I2C_SDA_PIN = 21;
constexpr int I2C_SCL_PIN = 22;
constexpr uint8_t MPU_I2C_ADDR = 0x68;
constexpr double MPU_OFFSET_X = 0.0;
constexpr double MPU_OFFSET_Y = 0.0;
constexpr bool ALLOW_DUMMY_MPU = true;

constexpr int SD_SCK_PIN = 18;
constexpr int SD_MISO_PIN = 19;
constexpr int SD_MOSI_PIN = 23;
constexpr int SD_CS_PIN = 13;

constexpr int AMP_SD_PIN = 14;
constexpr int I2S_LRC_PIN = 25;
constexpr int I2S_BCLK_PIN = 26;
constexpr int I2S_DIN_PIN = 27;

// -6 dB attenuation (16-bit signed right shift by 1) — keeps MAX98357A speaker crisp and distortion-free
constexpr int AUDIO_GAIN_SHIFT = 1;

constexpr int PORTAL_BUTTON_PIN = 0; // DevKit BOOT button
constexpr uint32_t PORTAL_BUTTON_HOLD_MS = 3000;
constexpr uint32_t PORTAL_TIMEOUT_MS = 600000;
constexpr const char* AP_PREFIX = "MITTEN-";

#ifndef MITTEN_AP_PASSWORD
#define MITTEN_AP_PASSWORD "mitten1234"
#endif

#ifndef MITTEN_RELAY_URL
#define MITTEN_RELAY_URL "wss://mitten-api-staging.onrender.com/ws/device"
#endif

} // namespace mitten_hw
