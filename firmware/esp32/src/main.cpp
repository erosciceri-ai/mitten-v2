#include <Arduino.h>
#include "esp_heap_caps.h"
#include "mitten_config.h"
#include "hardware_config.h"
#include "dispatcher.h"
#include "sensors_esp32.h"
#include "sd_audio_fs.h"
#include "audio_player_esp32.h"
#include "littlefs_storage.h"
#include "wifi_portal.h"
#include "relay_client.h"

namespace {

mitten_esp32::LittleFsStorage gStorage;
mitten_esp32::SensorsEsp32 gSensors;
mitten_esp32::SdAudioFS gSdFs;
mitten_esp32::AudioPlayerEsp32 gAudioPlayer(&gSdFs);

#ifndef MITTEN_TRANSPORT_SERIAL
mitten_esp32::WifiPortal* gWifi = nullptr;
mitten_esp32::RelayClient* gRelay = nullptr;
#endif

mitten::FirmwareDispatcher* gDispatcher = nullptr;
uint32_t gLastHealthMs = 0;
uint32_t gFlexStreamUntilMs = 0;
uint32_t gLastFlexPrintMs = 0;

void emitEnvelope(const std::string& ndjson) {
#ifdef MITTEN_TRANSPORT_SERIAL
  Serial.write(reinterpret_cast<const uint8_t*>(ndjson.data()), ndjson.size());
#else
  if (gRelay) {
    gRelay->enqueueOutbound(ndjson);
  }
#endif
}

} // namespace

void setup() {
  Serial.begin(115200);
  delay(250);

#ifndef MITTEN_TRANSPORT_SERIAL
  Serial.println("\n=== MITTEN V2 ESP32 C++ FIRMWARE ===");
  Serial.printf("[BOOT] version=%s freeHeap=%u dmaLargest=%u\n",
                mitten::FIRMWARE_VERSION,
                (unsigned)ESP.getFreeHeap(),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
#endif

  bool lfsOk = gStorage.begin();
  bool sdOk = gSdFs.begin();
  bool i2sOk = sdOk ? gAudioPlayer.begin() : false;
  bool sensorOk = gSensors.begin();

#ifndef MITTEN_TRANSPORT_SERIAL
  Serial.printf("[HW] LittleFS=%s SD=%s I2S=%s MPU=%s\n",
                lfsOk ? "OK" : "FAIL",
                sdOk ? "OK" : "FAIL",
                i2sOk ? "OK" : "FAIL",
                gSensors.hasMpu() ? "OK(0x68)" : (mitten_hw::ALLOW_DUMMY_MPU ? "DUMMY" : "FAIL"));
#else
  (void)lfsOk;
  (void)i2sOk;
  (void)sensorOk;
#endif

  gDispatcher = new mitten::FirmwareDispatcher(
      emitEnvelope,
      &gSensors,
      &gStorage,
      &gSdFs,
      &gAudioPlayer);
  gDispatcher->startup(millis());

#ifndef MITTEN_TRANSPORT_SERIAL
  Serial.printf("[PROFILE] loadedGestures=%u state=%s\n",
                (unsigned)gDispatcher->loadedGestureCount(),
                mitten::stateToString(gDispatcher->state()));

  gRelay = nullptr;
  gWifi = new mitten_esp32::WifiPortal(&gStorage, [](const std::string& code) {
    if (gRelay) gRelay->setPairCode(code);
  });
  gRelay = new mitten_esp32::RelayClient(&gStorage, gWifi, MITTEN_RELAY_URL);
  gWifi->begin();
  gRelay->begin();

  Serial.printf("[MEM] postInitFreeHeap=%u minFree=%u dmaLargest=%u\n",
                (unsigned)ESP.getFreeHeap(),
                (unsigned)ESP.getMinFreeHeap(),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
#endif
}

void loop() {
  uint32_t nowMs = millis();

#ifdef MITTEN_TRANSPORT_SERIAL
  int avail = Serial.available();
  if (avail > 0) {
    uint8_t buf[256];
    int toRead = avail < (int)sizeof(buf) ? avail : (int)sizeof(buf);
    int got = Serial.readBytes(buf, toRead);
    if (got > 0) {
      gDispatcher->feedBytes(nowMs, buf, static_cast<size_t>(got));
    }
  }
#else
  if (gWifi) gWifi->update(nowMs);
  if (gRelay) {
    gRelay->update(nowMs);
    std::string msg;
    while (gRelay->popInbound(msg)) {
      gDispatcher->feedBytes(nowMs, reinterpret_cast<const uint8_t*>(msg.data()), msg.size());
    }
  }
  if (nowMs - gLastHealthMs >= 30000) {
    gLastHealthMs = nowMs;
    Serial.printf("[HEARTBEAT] state=%s gestures=%u wifi=%d relay=%d freeHeap=%u dmaLargest=%u\n",
                  mitten::stateToString(gDispatcher->state()),
                  (unsigned)gDispatcher->loadedGestureCount(),
                  gWifi ? (int)gWifi->state() : -1,
                  gRelay ? (int)gRelay->state() : -1,
                  (unsigned)ESP.getFreeHeap(),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
  }
  while (Serial.available() > 0) {
    int c = Serial.read();
    if (c == 'F') {
      gFlexStreamUntilMs = nowMs + 15000;
    } else if (c == 'f') {
      gFlexStreamUntilMs = 0;
    } else if (c == 'P') {
      Serial.println("[DIAG] Triggering Track 1 playback...");
      gAudioPlayer.requestTrack(1);
    } else if (c == 'R') {
      mitten::SensorSample s{};
      std::string serr;
      bool ok = gSensors.captureSample(s, serr);
      Serial.printf("[DIAG] ok=%d state=%s gestures=%u playing=%d flex=[%d,%d,%d,%d,%d] mpu=[%.2f,%.2f]\n",
                    (int)ok,
                    mitten::stateToString(gDispatcher->state()),
                    (unsigned)gDispatcher->loadedGestureCount(),
                    (int)gAudioPlayer.isPlaying(),
                    (int)s.values[0], (int)s.values[1], (int)s.values[2],
                    (int)s.values[3], (int)s.values[4], s.values[5], s.values[6]);
    }
  }
  if (gFlexStreamUntilMs != 0) {
    if (static_cast<int32_t>(nowMs - gFlexStreamUntilMs) >= 0) {
      gFlexStreamUntilMs = 0;
    } else if (nowMs - gLastFlexPrintMs >= 150) {
      gLastFlexPrintMs = nowMs;
      mitten::SensorSample s{};
      std::string serr;
      if (gSensors.captureSample(s, serr)) {
        Serial.printf("[FLEX] 36=%d 34=%d 35=%d 32=%d 33=%d mpu=%.1f,%.1f\n",
                      (int)s.values[0], (int)s.values[1], (int)s.values[2],
                      (int)s.values[3], (int)s.values[4], s.values[5], s.values[6]);
      }
    }
  }
#endif

  gDispatcher->update(nowMs);
  bool playing = gAudioPlayer.update(nowMs);
  delay(playing ? 1 : 5);
}
