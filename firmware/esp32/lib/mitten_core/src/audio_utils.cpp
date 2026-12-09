#include "audio_utils.h"
#include "mitten_config.h"
#include <cstring>

namespace mitten {

uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
  uint32_t c = crc ^ 0xFFFFFFFFu;
  for (size_t i = 0; i < len; ++i) {
    c ^= data[i];
    for (int bit = 0; bit < 8; ++bit) {
      c = (c >> 1) ^ (0xEDB88320u & (~(c & 1u) + 1u));
    }
  }
  return c ^ 0xFFFFFFFFu;
}

static int b64Val(unsigned char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

bool decodeStrictBase64(const char* input, size_t maxDecodedBytes, std::vector<uint8_t>& out) {
  out.clear();
  if (!input) return false;
  size_t len = std::strlen(input);
  if (len == 0 || (len % 4) != 0) return false;

  size_t pad = 0;
  if (input[len - 1] == '=') {
    pad++;
    if (input[len - 2] == '=') pad++;
  }
  size_t decodedLen = (len / 4) * 3 - pad;
  if (decodedLen == 0 || decodedLen > maxDecodedBytes) return false;

  out.reserve(decodedLen);
  for (size_t i = 0; i < len; i += 4) {
    bool isLast = (i + 4 == len);
    int v0 = b64Val(static_cast<unsigned char>(input[i]));
    int v1 = b64Val(static_cast<unsigned char>(input[i + 1]));
    if (v0 < 0 || v1 < 0) return false;

    unsigned char c2 = static_cast<unsigned char>(input[i + 2]);
    unsigned char c3 = static_cast<unsigned char>(input[i + 3]);

    if (c2 == '=') {
      if (!isLast || c3 != '=') return false;
      if ((v1 & 0x0F) != 0) return false; // non-canonical padding bits
      out.push_back(static_cast<uint8_t>((v0 << 2) | (v1 >> 4)));
    } else if (c3 == '=') {
      if (!isLast) return false;
      int v2 = b64Val(c2);
      if (v2 < 0 || (v2 & 0x03) != 0) return false; // non-canonical padding bits
      out.push_back(static_cast<uint8_t>((v0 << 2) | (v1 >> 4)));
      out.push_back(static_cast<uint8_t>(((v1 & 0x0F) << 4) | (v2 >> 2)));
    } else {
      int v2 = b64Val(c2);
      int v3 = b64Val(c3);
      if (v2 < 0 || v3 < 0) return false;
      out.push_back(static_cast<uint8_t>((v0 << 2) | (v1 >> 4)));
      out.push_back(static_cast<uint8_t>(((v1 & 0x0F) << 4) | (v2 >> 2)));
      out.push_back(static_cast<uint8_t>(((v2 & 0x03) << 6) | v3));
    }
  }
  return out.size() == decodedLen;
}

static uint16_t readU16LE(const uint8_t* p) {
  return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

static uint32_t readU32LE(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

bool validateWavStream(IAudioFileReader* reader, uint32_t& outDataBytes, uint32_t& outDataOffset, std::string& outError) {
  if (!reader) {
    outError = "Missing WAV reader";
    return false;
  }
  uint32_t fileSize = reader->size();
  if (!reader->seek(0)) {
    outError = "WAV seek failed";
    return false;
  }
  uint8_t hdr[12];
  if (reader->read(hdr, 12) != 12 || std::memcmp(hdr, "RIFF", 4) != 0 || std::memcmp(hdr + 8, "WAVE", 4) != 0) {
    outError = "Expected RIFF/WAVE";
    return false;
  }
  uint32_t riffLen = readU32LE(hdr + 4);
  if (riffLen < 4 || riffLen > fileSize - 8) {
    outError = "Truncated RIFF";
    return false;
  }
  uint32_t end = riffLen + 8;
  bool validFormat = false;
  while (reader->tell() + 8 <= end) {
    uint8_t ch[8];
    if (reader->read(ch, 8) != 8) {
      outError = "Truncated WAV chunk";
      return false;
    }
    uint32_t size = readU32LE(ch + 4);
    uint32_t payloadStart = reader->tell();
    uint64_t nextChunk = static_cast<uint64_t>(payloadStart) + size + (size & 1u);
    if (nextChunk > end) {
      outError = "Chunk exceeds RIFF bounds";
      return false;
    }
    if (std::memcmp(ch, "fmt ", 4) == 0) {
      if (size < 16 || validFormat) {
        outError = "Invalid WAV format chunk";
        return false;
      }
      uint8_t fmt[16];
      if (reader->read(fmt, 16) != 16) {
        outError = "Invalid WAV format chunk";
        return false;
      }
      uint16_t audioFmt = readU16LE(fmt + 0);
      uint16_t channels = readU16LE(fmt + 2);
      uint32_t sampleRate = readU32LE(fmt + 4);
      uint32_t byteRate = readU32LE(fmt + 8);
      uint16_t blockAlign = readU16LE(fmt + 12);
      uint16_t bits = readU16LE(fmt + 14);
      if (audioFmt != 1 || channels != 1 || sampleRate != AUDIO_SAMPLE_RATE_HZ ||
          byteRate != AUDIO_SAMPLE_RATE_HZ * 2 || blockAlign != 2 || bits != 16) {
        outError = "Expected PCM16 mono 16000 Hz WAV";
        return false;
      }
      validFormat = true;
    } else if (std::memcmp(ch, "data", 4) == 0) {
      if (!validFormat || size == 0 || (size % 2) != 0) {
        outError = "Expected aligned PCM data after fmt";
        return false;
      }
      outDataBytes = size;
      outDataOffset = payloadStart;
      return true;
    }
    if (!reader->seek(static_cast<uint32_t>(nextChunk))) {
      outError = "WAV seek error";
      return false;
    }
  }
  outError = "Missing WAV data";
  return false;
}

} // namespace mitten
