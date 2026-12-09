#include "audio_player_esp32.h"
#include "audio_store.h"
#include "audio_utils.h"
#include "mitten_config.h"
#include "hardware_config.h"
#include "sd_audio_fs.h"
#include <Arduino.h>
#include <cstring>
#include "driver/i2s.h"

namespace mitten_esp32 {

AudioPlayerEsp32::AudioPlayerEsp32(mitten::IAudioFS* fs) : fs_(fs) {}

bool AudioPlayerEsp32::begin() {
  pinMode(mitten_hw::AMP_SD_PIN, OUTPUT);
  digitalWrite(mitten_hw::AMP_SD_PIN, LOW);
  if (i2sInstalled_) return true;

  i2s_config_t cfg = {};
  cfg.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX);
  cfg.sample_rate = mitten::AUDIO_SAMPLE_RATE_HZ;
  cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  cfg.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
  cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  cfg.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
  cfg.dma_buf_count = 6;
  cfg.dma_buf_len = 256;
  cfg.use_apll = false;
  cfg.tx_desc_auto_clear = true;

  i2s_pin_config_t pins = {};
  pins.bck_io_num = mitten_hw::I2S_BCLK_PIN;
  pins.ws_io_num = mitten_hw::I2S_LRC_PIN;
  pins.data_out_num = mitten_hw::I2S_DIN_PIN;
  pins.data_in_num = I2S_PIN_NO_CHANGE;

  if (i2s_driver_install(I2S_NUM_0, &cfg, 0, nullptr) != ESP_OK) {
    return false;
  }
  if (i2s_set_pin(I2S_NUM_0, &pins) != ESP_OK) {
    i2s_driver_uninstall(I2S_NUM_0);
    return false;
  }
  i2s_zero_dma_buffer(I2S_NUM_0);
  i2sInstalled_ = true;
  return true;
}

bool AudioPlayerEsp32::requestTrack(int track) {
  if (!i2sInstalled_ || !fs_ || !fs_->isMounted() || active_) return false;
  if (track < 1 || track > mitten::AUDIO_TRACKS) return false;

  std::string path = mitten::AudioStore::finalPath(track);
  mitten::IAudioFileReader* reader = fs_->openRead(path.c_str());
  if (!reader) return false;

  uint32_t dataBytes = 0;
  uint32_t dataOffset = 0;
  std::string wavErr;
  bool ok = mitten::validateWavStream(reader, dataBytes, dataOffset, wavErr);
  if (!ok) {
    fs_->closeRead(reader);
    return false;
  }

  auto* sdReader = static_cast<SdFileReader*>(reader);
  source_ = sdReader->raw();
  sdReader->raw() = File();
  delete sdReader;

  if (!source_ || !source_.seek(dataOffset)) {
    stop();
    return false;
  }

  remainingBytes_ = dataBytes;
  pendingBytes_ = 0;
  pendingOffset_ = 0;
  draining_ = false;
  active_ = true;
  digitalWrite(mitten_hw::AMP_SD_PIN, HIGH);
  return true;
}

bool AudioPlayerEsp32::update(uint32_t nowMs) {
  if (!active_) return false;

  if (pendingBytes_ == 0 && remainingBytes_ > 0) {
    size_t want = remainingBytes_ < sizeof(monoBuf_) ? remainingBytes_ : sizeof(monoBuf_);
    int got = source_.read(reinterpret_cast<uint8_t*>(monoBuf_), want);
    if (got <= 0 || (got % 2) != 0) {
      stop();
      return false;
    }
    size_t samples = static_cast<size_t>(got) / 2;
    for (size_t i = 0; i < samples; ++i) {
      int16_t s = static_cast<int16_t>(monoBuf_[i] >> mitten_hw::AUDIO_GAIN_SHIFT);
      stereoBuf_[i * 2] = s;
      stereoBuf_[i * 2 + 1] = s;
    }
    pendingBytes_ = samples * 4;
    pendingOffset_ = 0;
    remainingBytes_ -= static_cast<uint32_t>(got);
  }

  if (pendingOffset_ < pendingBytes_) {
    size_t written = 0;
    esp_err_t err = i2s_write(
        I2S_NUM_0,
        reinterpret_cast<const uint8_t*>(stereoBuf_) + pendingOffset_,
        pendingBytes_ - pendingOffset_,
        &written,
        pdMS_TO_TICKS(5));
    if (err != ESP_OK) {
      stop();
      return false;
    }
    pendingOffset_ += written;
    if (pendingOffset_ >= pendingBytes_) {
      pendingBytes_ = 0;
      pendingOffset_ = 0;
    }
    return true;
  }

  if (remainingBytes_ > 0) return true;

  if (!draining_) {
    i2s_zero_dma_buffer(I2S_NUM_0);
    draining_ = true;
    drainStartMs_ = nowMs;
    return true;
  }

  if (nowMs - drainStartMs_ >= 220) {
    stop();
    return false;
  }
  return true;
}

void AudioPlayerEsp32::stop() {
  digitalWrite(mitten_hw::AMP_SD_PIN, LOW);
  if (source_) {
    source_.close();
  }
  if (i2sInstalled_) {
    i2s_zero_dma_buffer(I2S_NUM_0);
  }
  active_ = false;
  remainingBytes_ = 0;
  pendingBytes_ = 0;
  pendingOffset_ = 0;
  draining_ = false;
}

void AudioPlayerEsp32::deinitialize() {
  stop();
  if (i2sInstalled_) {
    i2s_driver_uninstall(I2S_NUM_0);
    i2sInstalled_ = false;
  }
}

} // namespace mitten_esp32
