#include "sd_audio_fs.h"
#include "hardware_config.h"
#include <cstring>

namespace mitten_esp32 {

bool SdAudioFS::begin() {
  spi_.begin(mitten_hw::SD_SCK_PIN, mitten_hw::SD_MISO_PIN, mitten_hw::SD_MOSI_PIN, mitten_hw::SD_CS_PIN);
  mounted_ = SD.begin(mitten_hw::SD_CS_PIN, spi_, 4000000);
  if (!mounted_) {
    mounted_ = SD.begin(mitten_hw::SD_CS_PIN, spi_, 1000000);
  }
  return mounted_;
}

bool SdAudioFS::ensureAudioDirs() {
  if (!mounted_) return false;
  if (!SD.exists("/audio")) {
    if (!SD.mkdir("/audio")) return false;
  }
  if (!SD.exists("/staging")) {
    if (!SD.mkdir("/staging")) return false;
  }
  return true;
}

uint64_t SdAudioFS::freeBytes() {
  if (!mounted_) return 0;
  uint64_t total = SD.totalBytes();
  uint64_t used = SD.usedBytes();
  return total >= used ? (total - used) : 0;
}

bool SdAudioFS::fileExists(const char* path) {
  return mounted_ && SD.exists(path);
}

bool SdAudioFS::fileSize(const char* path, uint32_t& outSize) {
  if (!mounted_ || !SD.exists(path)) return false;
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  outSize = static_cast<uint32_t>(f.size());
  f.close();
  return true;
}

bool SdAudioFS::listStagingFiles(std::vector<std::string>& outNames) {
  outNames.clear();
  if (!mounted_ || !SD.exists("/staging")) return false;
  File dir = SD.open("/staging");
  if (!dir || !dir.isDirectory()) {
    if (dir) dir.close();
    return false;
  }
  while (File entry = dir.openNextFile()) {
    const char* rawName = entry.name();
    if (rawName) {
      const char* base = std::strrchr(rawName, '/');
      outNames.emplace_back(base ? (base + 1) : rawName);
    }
    entry.close();
  }
  dir.close();
  return true;
}

bool SdAudioFS::removeFile(const char* path) {
  if (!mounted_) return false;
  if (!SD.exists(path)) return true;
  return SD.remove(path);
}

bool SdAudioFS::renameFile(const char* from, const char* to) {
  if (!mounted_) return false;
  return SD.rename(from, to);
}

bool SdAudioFS::createEmpty(const char* path) {
  if (!mounted_) return false;
  File f = SD.open(path, FILE_WRITE);
  if (!f) return false;
  f.close();
  return true;
}

bool SdAudioFS::appendBytes(const char* path, const uint8_t* data, size_t len) {
  if (!mounted_) return false;
  File f = SD.open(path, FILE_APPEND);
  if (!f) return false;
  size_t written = f.write(data, len);
  f.close();
  return written == len;
}

mitten::IAudioFileReader* SdAudioFS::openRead(const char* path) {
  if (!mounted_ || !SD.exists(path)) return nullptr;
  File f = SD.open(path, FILE_READ);
  if (!f) return nullptr;
  return new SdFileReader(std::move(f));
}

void SdAudioFS::closeRead(mitten::IAudioFileReader* reader) {
  if (!reader) return;
  auto* sdReader = static_cast<SdFileReader*>(reader);
  if (sdReader->raw()) sdReader->raw().close();
  delete sdReader;
}

} // namespace mitten_esp32
