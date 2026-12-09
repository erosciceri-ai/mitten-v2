#pragma once

#include <ArduinoJson.h>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "mitten_config.h"

namespace mitten {

struct FrameParseError {
  std::string type;
  std::string message;
};

struct ParseItem {
  bool isError = false;
  FrameParseError error;
  std::string rawJson;
};

class NdjsonParser {
 public:
  explicit NdjsonParser(size_t maxMessageBytes = BOOTSTRAP_MAX_MESSAGE_BYTES);

  void push(const uint8_t* data, size_t len, std::vector<ParseItem>& outItems);
  bool hasPending() const { return !pending_.empty(); }
  size_t pendingBytes() const { return pending_.size(); }
  bool discardIncomplete(FrameParseError& outError);
  void reset();

  static bool isValidUtf8(const uint8_t* data, size_t len);
  static bool isBlankAscii(const uint8_t* data, size_t len);

 private:
  size_t maxMessageBytes_;
  std::string pending_;
  bool discardingOversized_ = false;
};

} // namespace mitten
