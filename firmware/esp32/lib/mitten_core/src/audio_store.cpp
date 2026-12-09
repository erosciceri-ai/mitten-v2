#include "audio_store.h"
#include "audio_utils.h"
#include "mitten_config.h"
#include <cstdio>

namespace mitten {

AudioStore::AudioStore(IAudioFS* fs, IAudioPlayer* player)
    : fs_(fs), player_(player) {}

std::string AudioStore::finalPath(int track) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "/audio/%04d.wav", track);
  return std::string(buf);
}

std::string AudioStore::stagingPath(int track) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "/staging/%04d.part", track);
  return std::string(buf);
}

AudioStoreError AudioStore::makeErr(const char* code, const char* msg) {
  AudioStoreError e;
  e.ok = false;
  e.code = code;
  e.message = msg;
  return e;
}

AudioStoreError AudioStore::begin(uint32_t nowMs, int track, uint32_t size, uint32_t crc32) {
  tick(nowMs);
  if (track < 1 || track > AUDIO_TRACKS) {
    return makeErr(ERR_AUDIO_INVALID_TRACK, "audioTrack debe ser un entero entre 1 y 50");
  }
  if (size < AUDIO_MIN_TRACK_BYTES || size > AUDIO_MAX_TRACK_BYTES) {
    AudioStoreError e = makeErr(ERR_AUDIO_TOO_LARGE, "Tamano de pista fuera de rango");
    e.hasMaxBytes = true;
    e.maxBytes = AUDIO_MAX_TRACK_BYTES;
    return e;
  }
  if (!fs_ || !fs_->isMounted()) {
    return makeErr(ERR_AUDIO_UNAVAILABLE, "MicroSD no disponible");
  }
  if (active_ || (player_ && player_->isPlaying())) {
    return makeErr(ERR_AUDIO_BUSY, "Hay una carga en curso o el guante esta reproduciendo");
  }
  if (!fs_->ensureAudioDirs()) {
    return makeErr(ERR_AUDIO_IO, "No se pudo preparar la carga en la microSD");
  }
  recover();
  if (fs_->freeBytes() < static_cast<uint64_t>(size) + AUDIO_SPACE_MARGIN_BYTES) {
    return makeErr(ERR_AUDIO_NO_SPACE, "No hay espacio suficiente en la microSD");
  }
  std::string staging = stagingPath(track);
  if (!fs_->createEmpty(staging.c_str())) {
    return makeErr(ERR_AUDIO_IO, "No se pudo preparar la carga en la microSD");
  }

  active_ = true;
  track_ = track;
  size_ = size;
  crc_ = crc32;
  runningCrc_ = 0;
  written_ = 0;
  touchedMs_ = nowMs;
  stagingFile_ = staging;
  return AudioStoreError{};
}

AudioStoreError AudioStore::chunk(uint32_t nowMs, int track, uint32_t offset, const uint8_t* data, size_t len, uint32_t& outOffset) {
  if (!active_ || track_ != track) {
    return makeErr(ERR_AUDIO_NO_UPLOAD, "No hay una carga activa para esa pista");
  }
  touchedMs_ = nowMs;
  if (!data || len == 0 || len > AUDIO_CHUNK_MAX_BYTES) {
    AudioStoreError e = makeErr(ERR_AUDIO_BAD_CHUNK, "Fragmento vacio o demasiado grande");
    e.hasMaxBytes = true;
    e.maxBytes = AUDIO_CHUNK_MAX_BYTES;
    return e;
  }
  if (offset != written_) {
    AudioStoreError e = makeErr(ERR_AUDIO_BAD_OFFSET, "Desplazamiento inesperado");
    e.hasOffset = true;
    e.expectedOffset = written_;
    return e;
  }
  if (written_ + len > size_) {
    return makeErr(ERR_AUDIO_TOO_LARGE, "El fragmento excede el tamano declarado");
  }
  if (!fs_->appendBytes(stagingFile_.c_str(), data, len)) {
    discard();
    return makeErr(ERR_AUDIO_IO, "Fallo la escritura en la microSD");
  }
  runningCrc_ = crc32Update(runningCrc_, data, len);
  written_ += static_cast<uint32_t>(len);
  touchedMs_ = nowMs;
  outOffset = written_;
  return AudioStoreError{};
}

AudioStoreError AudioStore::commit(int track, uint32_t& outSize) {
  if (!active_ || track_ != track) {
    return makeErr(ERR_AUDIO_NO_UPLOAD, "No hay una carga activa para esa pista");
  }
  if (written_ != size_ || runningCrc_ != crc_) {
    discard();
    return makeErr(ERR_AUDIO_INTEGRITY, "El tamano o el CRC32 no coinciden");
  }

  IAudioFileReader* reader = fs_->openRead(stagingFile_.c_str());
  if (!reader) {
    discard();
    return makeErr(ERR_AUDIO_IO, "Fallo la verificacion en la microSD");
  }
  uint32_t dataBytes = 0;
  uint32_t dataOffset = 0;
  std::string wavErr;
  bool wavOk = validateWavStream(reader, dataBytes, dataOffset, wavErr);
  fs_->closeRead(reader);
  if (!wavOk) {
    discard();
    return makeErr(ERR_AUDIO_INVALID_WAV, wavErr.c_str());
  }

  std::string fin = finalPath(track);
  fs_->removeFile(fin.c_str());
  if (!fs_->renameFile(stagingFile_.c_str(), fin.c_str())) {
    discard();
    return makeErr(ERR_AUDIO_IO, "No se pudo publicar la pista");
  }

  outSize = size_;
  active_ = false;
  stagingFile_.clear();
  return AudioStoreError{};
}

bool AudioStore::abort() {
  if (active_) discard();
  return true;
}

bool AudioStore::removeTrack(int track) {
  if (!fs_ || !fs_->isMounted()) return false;
  if (track < 1 || track > AUDIO_TRACKS) return false;
  if (active_ || (player_ && player_->isPlaying())) return false;
  return fs_->removeFile(finalPath(track).c_str());
}

void AudioStore::tick(uint32_t nowMs) {
  if (active_ && (nowMs - touchedMs_ > AUDIO_UPLOAD_TIMEOUT_MS)) {
    discard();
  }
}

int AudioStore::recover() {
  if (!fs_ || !fs_->isMounted()) return 0;
  std::vector<std::string> names;
  if (!fs_->listStagingFiles(names)) return 0;
  for (const auto& n : names) {
    std::string p = "/staging/" + n;
    fs_->removeFile(p.c_str());
  }
  return static_cast<int>(names.size());
}

std::vector<TrackSummary> AudioStore::summary(int trackOrZero) const {
  std::vector<TrackSummary> out;
  if (!fs_ || !fs_->isMounted()) return out;
  if (trackOrZero > 0) {
    if (trackOrZero > AUDIO_TRACKS) return out;
    std::string p = finalPath(trackOrZero);
    IAudioFileReader* reader = fs_->openRead(p.c_str());
    if (!reader) return out;
    uint32_t totalSize = reader->size();
    uint32_t crc = 0;
    uint8_t buf[512];
    while (true) {
      size_t n = reader->read(buf, sizeof(buf));
      if (n == 0) break;
      crc = crc32Update(crc, buf, n);
    }
    fs_->closeRead(reader);
    TrackSummary ts;
    ts.track = trackOrZero;
    ts.sizeBytes = totalSize;
    ts.hasCrc32 = true;
    ts.crc32 = crc;
    out.push_back(ts);
    return out;
  }

  for (int t = 1; t <= AUDIO_TRACKS; ++t) {
    uint32_t sz = 0;
    if (fs_->fileSize(finalPath(t).c_str(), sz)) {
      TrackSummary ts;
      ts.track = t;
      ts.sizeBytes = sz;
      out.push_back(ts);
    }
  }
  return out;
}

void AudioStore::discard() {
  std::string path = stagingFile_;
  active_ = false;
  stagingFile_.clear();
  if (fs_ && !path.empty()) {
    fs_->removeFile(path.c_str());
  }
}

} // namespace mitten
