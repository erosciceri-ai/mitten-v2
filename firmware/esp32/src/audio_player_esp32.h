#pragma once

#include <SD.h>
#include <cstdint>
#include "mitten_types.h"

namespace mitten_esp32 {

class AudioPlayerEsp32 : public mitten::IAudioPlayer {
 public:
  explicit AudioPlayerEsp32(mitten::IAudioFS* fs);
  bool begin();
  void stop();
  void deinitialize();

  bool isPlaying() const override { return active_; }
  bool requestTrack(int track) override;
  bool update(uint32_t nowMs);

 private:
  mitten::IAudioFS* fs_;
  bool i2sInstalled_ = false;
  bool active_ = false;
  File source_;
  uint32_t totalDataBytes_ = 0;
  uint32_t remainingBytes_ = 0;
  bool draining_ = false;
  uint32_t drainStartMs_ = 0;

  int16_t monoBuf_[256];
  int16_t stereoBuf_[512];
  size_t pendingBytes_ = 0;
  size_t pendingOffset_ = 0;
};

} // namespace mitten_esp32
