#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "mitten_types.h"

namespace mitten {

uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len);
bool decodeStrictBase64(const char* input, size_t maxDecodedBytes, std::vector<uint8_t>& out);
bool validateWavStream(IAudioFileReader* reader, uint32_t& outDataBytes, uint32_t& outDataOffset, std::string& outError);

} // namespace mitten
