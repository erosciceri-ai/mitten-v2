#include "framing.h"
#include <cstdio>
#include <cstring>

namespace mitten {

NdjsonParser::NdjsonParser(size_t maxMessageBytes)
    : maxMessageBytes_(maxMessageBytes > 0 ? maxMessageBytes : BOOTSTRAP_MAX_MESSAGE_BYTES) {}

bool NdjsonParser::isBlankAscii(const uint8_t* data, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    if (data[i] != 0x20 && data[i] != 0x09) return false;
  }
  return true;
}

bool NdjsonParser::isValidUtf8(const uint8_t* data, size_t len) {
  size_t i = 0;
  while (i < len) {
    uint8_t b = data[i];
    if (b <= 0x7F) {
      i += 1;
    } else if ((b & 0xE0) == 0xC0) {
      if (i + 1 >= len || (data[i + 1] & 0xC0) != 0x80 || b < 0xC2) return false;
      i += 2;
    } else if ((b & 0xF0) == 0xE0) {
      if (i + 2 >= len || (data[i + 1] & 0xC0) != 0x80 || (data[i + 2] & 0xC0) != 0x80) return false;
      if (b == 0xE0 && data[i + 1] < 0xA0) return false;
      if (b == 0xED && data[i + 1] >= 0xA0) return false;
      i += 3;
    } else if ((b & 0xF8) == 0xF0) {
      if (i + 3 >= len || (data[i + 1] & 0xC0) != 0x80 || (data[i + 2] & 0xC0) != 0x80 || (data[i + 3] & 0xC0) != 0x80) return false;
      if (b == 0xF0 && data[i + 1] < 0x90) return false;
      if (b > 0xF4 || (b == 0xF4 && data[i + 1] > 0x8F)) return false;
      i += 4;
    } else {
      return false;
    }
  }
  return true;
}

void NdjsonParser::push(const uint8_t* data, size_t len, std::vector<ParseItem>& outItems) {
  if (!data || len == 0) return;
  size_t pos = 0;

  if (discardingOversized_) {
    const void* found = std::memchr(data, '\n', len);
    if (!found) return;
    discardingOversized_ = false;
    pos = static_cast<const uint8_t*>(found) - data + 1;
    if (pos >= len) return;
  }

  std::string buffer;
  if (!pending_.empty()) {
    buffer = std::move(pending_);
    pending_.clear();
    buffer.append(reinterpret_cast<const char*>(data + pos), len - pos);
  } else {
    buffer.assign(reinterpret_cast<const char*>(data + pos), len - pos);
  }

  size_t cursor = 0;
  while (cursor < buffer.size()) {
    size_t nl = buffer.find('\n', cursor);
    if (nl == std::string::npos) {
      size_t rem = buffer.size() - cursor;
      bool splitCrlf = (rem == maxMessageBytes_ + 1) && (buffer.back() == '\r');
      if (rem > maxMessageBytes_ && !splitCrlf) {
        ParseItem item;
        item.isError = true;
        item.error.type = "MESSAGE_TOO_LARGE";
        char msg[96];
        std::snprintf(msg, sizeof(msg), "Frame exceeds maxMessageBytes (%u > %u)",
                      (unsigned)rem, (unsigned)maxMessageBytes_);
        item.error.message = msg;
        outItems.push_back(std::move(item));
        discardingOversized_ = true;
      } else {
        pending_.assign(buffer.data() + cursor, rem);
      }
      break;
    }

    size_t lineEnd = nl;
    if (lineEnd > cursor && buffer[lineEnd - 1] == '\r') {
      lineEnd -= 1;
    }
    size_t lineLen = lineEnd - cursor;
    const uint8_t* linePtr = reinterpret_cast<const uint8_t*>(buffer.data() + cursor);
    cursor = nl + 1;

    if (lineLen > maxMessageBytes_) {
      ParseItem item;
      item.isError = true;
      item.error.type = "MESSAGE_TOO_LARGE";
      char msg[96];
      std::snprintf(msg, sizeof(msg), "Frame exceeds maxMessageBytes (%u > %u)",
                    (unsigned)lineLen, (unsigned)maxMessageBytes_);
      item.error.message = msg;
      outItems.push_back(std::move(item));
      continue;
    }

    if (isBlankAscii(linePtr, lineLen)) {
      continue;
    }

    if (!isValidUtf8(linePtr, lineLen)) {
      ParseItem item;
      item.isError = true;
      item.error.type = "INVALID_UTF8";
      item.error.message = "Invalid UTF-8 frame";
      outItems.push_back(std::move(item));
      continue;
    }

    std::string raw(reinterpret_cast<const char*>(linePtr), lineLen);
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, raw);
    if (err) {
      ParseItem item;
      item.isError = true;
      item.error.type = "INVALID_JSON";
      item.error.message = std::string("Invalid JSON frame: ") + err.c_str();
      outItems.push_back(std::move(item));
      continue;
    }
    if (!doc.is<JsonObject>()) {
      ParseItem item;
      item.isError = true;
      item.error.type = "INVALID_MESSAGE";
      item.error.message = "Envelope must be a JSON object";
      outItems.push_back(std::move(item));
      continue;
    }

    ParseItem item;
    item.isError = false;
    item.rawJson = std::move(raw);
    outItems.push_back(std::move(item));
  }
}

bool NdjsonParser::discardIncomplete(FrameParseError& outError) {
  if (pending_.empty()) return false;
  size_t n = pending_.size();
  reset();
  outError.type = "INCOMPLETE_MESSAGE";
  char msg[96];
  std::snprintf(msg, sizeof(msg), "Incomplete frame discarded after timeout (%u bytes)", (unsigned)n);
  outError.message = msg;
  return true;
}

void NdjsonParser::reset() {
  pending_.clear();
  discardingOversized_ = false;
}

} // namespace mitten
