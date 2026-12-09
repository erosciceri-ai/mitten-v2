#pragma once

#include <SD.h>
#include <SPI.h>
#include "mitten_types.h"

namespace mitten_esp32 {

class SdFileReader : public mitten::IAudioFileReader {
 public:
  explicit SdFileReader(File f) : file_(std::move(f)) {}
  uint32_t size() const override { return file_ ? static_cast<uint32_t>(file_.size()) : 0; }
  uint32_t tell() const override { return file_ ? static_cast<uint32_t>(file_.position()) : 0; }
  bool seek(uint32_t pos) override { return file_ ? file_.seek(pos) : false; }
  size_t read(uint8_t* dst, size_t len) override {
    if (!file_) return 0;
    int r = file_.read(dst, len);
    return r > 0 ? static_cast<size_t>(r) : 0;
  }
  File& raw() { return file_; }

 private:
  mutable File file_;
};

class SdAudioFS : public mitten::IAudioFS {
 public:
  bool begin();
  bool isMounted() const override { return mounted_; }
  bool ensureAudioDirs() override;
  uint64_t freeBytes() override;
  bool fileExists(const char* path) override;
  bool fileSize(const char* path, uint32_t& outSize) override;
  bool listStagingFiles(std::vector<std::string>& outNames) override;
  bool removeFile(const char* path) override;
  bool renameFile(const char* from, const char* to) override;
  bool createEmpty(const char* path) override;
  bool appendBytes(const char* path, const uint8_t* data, size_t len) override;
  mitten::IAudioFileReader* openRead(const char* path) override;
  void closeRead(mitten::IAudioFileReader* reader) override;

 private:
  SPIClass spi_{VSPI};
  bool mounted_ = false;
};

} // namespace mitten_esp32
