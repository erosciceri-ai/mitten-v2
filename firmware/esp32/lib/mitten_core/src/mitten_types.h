#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mitten {

enum class FirmwareState {
  INITIALIZING,
  CALIBRATING,
  IDLE,
  CAPTURING,
  SYNCING,
  ERROR_STATE
};

inline const char* stateToString(FirmwareState st) {
  switch (st) {
    case FirmwareState::INITIALIZING: return "INITIALIZING";
    case FirmwareState::CALIBRATING:  return "CALIBRATING";
    case FirmwareState::IDLE:         return "IDLE";
    case FirmwareState::CAPTURING:    return "CAPTURING";
    case FirmwareState::SYNCING:      return "SYNCING";
    case FirmwareState::ERROR_STATE:  return "ERROR";
  }
  return "ERROR";
}

struct SensorSample {
  double values[7] = {0, 0, 0, 0, 0, 0, 0};
};

struct GestureSummary {
  double min[7] = {0, 0, 0, 0, 0, 0, 0};
  double max[7] = {0, 0, 0, 0, 0, 0, 0};
  double mean[7] = {0, 0, 0, 0, 0, 0, 0};
};

struct GestureSlot {
  int32_t id = 0;
  int audioTrack = 0;
  std::string name;
  GestureSummary summary;
};

struct ProfileMeta {
  std::string profileId;
  std::string profileRevision;
  int gestureCount = 0;
  bool valid = false;
};

struct ActiveSyncInfo {
  std::string syncId;
  std::string profileId;
  std::string profileRevision;
  int expectedGestureCount = 0;
  int receivedCount = 0;
  int nextIndex = 0;
};

struct FirmwareErrorInfo {
  std::string code;
  std::string message;
  bool present = false;
};

class ISensorProvider {
 public:
  virtual ~ISensorProvider() = default;
  virtual bool calibrate(std::string& errorOut) = 0;
  virtual bool captureSample(SensorSample& out, std::string& errorOut) = 0;
};

class IAudioPlayer {
 public:
  virtual ~IAudioPlayer() = default;
  virtual bool isPlaying() const = 0;
  virtual bool requestTrack(int track) = 0;
};

class IAudioFileReader {
 public:
  virtual ~IAudioFileReader() = default;
  virtual uint32_t size() const = 0;
  virtual uint32_t tell() const = 0;
  virtual bool seek(uint32_t pos) = 0;
  virtual size_t read(uint8_t* dst, size_t len) = 0;
};

class IAudioFS {
 public:
  virtual ~IAudioFS() = default;
  virtual bool isMounted() const = 0;
  virtual bool ensureAudioDirs() = 0;
  virtual uint64_t freeBytes() = 0;
  virtual bool fileExists(const char* path) = 0;
  virtual bool fileSize(const char* path, uint32_t& outSize) = 0;
  virtual bool listStagingFiles(std::vector<std::string>& outNames) = 0;
  virtual bool removeFile(const char* path) = 0;
  virtual bool renameFile(const char* from, const char* to) = 0;
  virtual bool createEmpty(const char* path) = 0;
  virtual bool appendBytes(const char* path, const uint8_t* data, size_t len) = 0;
  virtual IAudioFileReader* openRead(const char* path) = 0;
  virtual void closeRead(IAudioFileReader* reader) = 0;
};

class IProfileStorage {
 public:
  virtual ~IProfileStorage() = default;
  virtual bool loadProfile(ProfileMeta& metaOut, std::vector<GestureSlot>& slotsOut) = 0;
  virtual bool stagingExists() = 0;
  virtual bool beginStaging(const std::string& headerJsonLine) = 0;
  virtual bool appendStagingLine(const std::string& gestureJsonLine) = 0;
  virtual void removeStaging() = 0;
  virtual bool promoteStagingToProfile(const ProfileMeta& meta, std::vector<GestureSlot>& slotsOut) = 0;
};

} // namespace mitten
