#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "mitten_types.h"

namespace mitten {

struct AudioStoreError {
  bool ok = true;
  std::string code;
  std::string message;
  bool hasMaxBytes = false;
  uint32_t maxBytes = 0;
  bool hasOffset = false;
  uint32_t expectedOffset = 0;
};

struct TrackSummary {
  int track = 0;
  uint32_t sizeBytes = 0;
  bool hasCrc32 = false;
  uint32_t crc32 = 0;
};

class AudioStore {
 public:
  AudioStore(IAudioFS* fs, IAudioPlayer* player = nullptr);

  static std::string finalPath(int track);
  static std::string stagingPath(int track);

  AudioStoreError begin(uint32_t nowMs, int track, uint32_t size, uint32_t crc32);
  AudioStoreError chunk(uint32_t nowMs, int track, uint32_t offset, const uint8_t* data, size_t len, uint32_t& outOffset);
  AudioStoreError commit(int track, uint32_t& outSize);
  bool abort();
  bool removeTrack(int track);

  void tick(uint32_t nowMs);
  int recover();
  bool isUploading() const { return active_; }
  std::vector<TrackSummary> summary(int trackOrZero) const;

 private:
  void discard();
  static AudioStoreError makeErr(const char* code, const char* msg);

  IAudioFS* fs_;
  IAudioPlayer* player_;

  bool active_ = false;
  int track_ = 0;
  uint32_t size_ = 0;
  uint32_t crc_ = 0;
  uint32_t runningCrc_ = 0;
  uint32_t written_ = 0;
  uint32_t touchedMs_ = 0;
  std::string stagingFile_;
};

} // namespace mitten
