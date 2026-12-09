#include "envelopes.h"
#include <cstring>

namespace mitten {

static bool isRequestIdChar(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
         c == '.' || c == '_' || c == ':' || c == '-';
}

bool isValidRequestId(const char* id) {
  if (!id) return false;
  size_t len = std::strlen(id);
  if (len < 1 || len > 64) return false;
  for (size_t i = 0; i < len; ++i) {
    if (!isRequestIdChar(id[i])) return false;
  }
  return true;
}

bool isValidRevision(const char* rev) {
  if (!rev) return false;
  size_t len = std::strlen(rev);
  if (len < 1 || len > PROFILE_REVISION_MAX_LENGTH) return false;
  for (size_t i = 0; i < len; ++i) {
    if (!isRequestIdChar(rev[i])) return false;
  }
  return true;
}

bool validateRequestEnvelope(const JsonObjectConst& obj, std::string& errorOut) {
  JsonVariantConst v = obj["v"];
  if (v.is<bool>() || !v.is<int64_t>() || v.as<int64_t>() < 1) {
    errorOut = "Envelope v must be a positive integer";
    return false;
  }
  JsonVariantConst type = obj["type"];
  if (!type.is<const char*>() || std::strcmp(type.as<const char*>(), "request") != 0) {
    errorOut = "Envelope type must be \"request\"";
    return false;
  }
  JsonVariantConst id = obj["id"];
  if (!id.is<const char*>() || !isValidRequestId(id.as<const char*>())) {
    errorOut = "Request id must match ^[A-Za-z0-9._:-]{1,64}$";
    return false;
  }
  JsonVariantConst cmd = obj["command"];
  if (!cmd.is<const char*>() || std::strlen(cmd.as<const char*>()) == 0) {
    errorOut = "Request command must be a non-empty string";
    return false;
  }
  JsonVariantConst payload = obj["payload"];
  if (!payload.is<JsonObjectConst>()) {
    errorOut = "Request payload must be an object";
    return false;
  }
  return true;
}

bool serializeEnvelope(const JsonDocument& doc, std::string& outNdjson) {
  outNdjson.clear();
  serializeJson(doc, outNdjson);
  if (outNdjson.size() > BOOTSTRAP_MAX_MESSAGE_BYTES) {
    outNdjson.clear();
    return false;
  }
  outNdjson.push_back('\n');
  return true;
}

std::string buildHandshakeResponse(const char* requestId, FirmwareState state) {
  JsonDocument doc;
  doc["v"] = PROTOCOL_VERSION;
  doc["type"] = "response";
  doc["id"] = requestId;
  doc["ok"] = true;
  JsonObject res = doc["result"].to<JsonObject>();
  res["device"] = DEVICE_NAME;
  res["firmwareVersion"] = FIRMWARE_VERSION;
  res["protocolVersion"] = PROTOCOL_VERSION;
  res["state"] = stateToString(state);
  JsonObject caps = res["capabilities"].to<JsonObject>();
  caps["maxGestures"] = MAX_GESTURES;
  caps["maxMessageBytes"] = BOOTSTRAP_MAX_MESSAGE_BYTES;
  std::string out;
  serializeEnvelope(doc, out);
  return out;
}

std::string buildStatusResponse(
    const char* requestId,
    FirmwareState state,
    const ProfileMeta* activeProfile,
    const ActiveSyncInfo* activeSync,
    const FirmwareErrorInfo* error) {
  JsonDocument doc;
  doc["v"] = PROTOCOL_VERSION;
  doc["type"] = "response";
  doc["id"] = requestId;
  doc["ok"] = true;
  JsonObject res = doc["result"].to<JsonObject>();
  res["state"] = stateToString(state);

  if (activeProfile && activeProfile->valid) {
    JsonObject ap = res["activeProfile"].to<JsonObject>();
    ap["profileId"] = activeProfile->profileId;
    ap["profileRevision"] = activeProfile->profileRevision;
    ap["gestureCount"] = activeProfile->gestureCount;
  } else {
    res["activeProfile"] = nullptr;
  }

  if (activeSync) {
    JsonObject as = res["activeSync"].to<JsonObject>();
    as["syncId"] = activeSync->syncId;
    as["profileId"] = activeSync->profileId;
    as["profileRevision"] = activeSync->profileRevision;
    as["expectedGestureCount"] = activeSync->expectedGestureCount;
    as["receivedCount"] = activeSync->receivedCount;
    as["nextIndex"] = activeSync->nextIndex;
  } else {
    res["activeSync"] = nullptr;
  }

  if (error && error->present) {
    JsonObject er = res["error"].to<JsonObject>();
    er["code"] = error->code;
    er["message"] = error->message;
  } else {
    res["error"] = nullptr;
  }

  std::string out;
  serializeEnvelope(doc, out);
  return out;
}

std::string buildErrorResponse(
    const char* requestId,
    const char* code,
    const char* message,
    const JsonDocument* details) {
  JsonDocument doc;
  doc["v"] = PROTOCOL_VERSION;
  doc["type"] = "response";
  doc["id"] = requestId;
  doc["ok"] = false;
  JsonObject err = doc["error"].to<JsonObject>();
  err["code"] = code;
  err["message"] = (message && message[0]) ? message : "Firmware error";
  if (details && !details->isNull()) {
    err["details"] = details->as<JsonVariantConst>();
  }
  std::string out;
  serializeEnvelope(doc, out);
  return out;
}

std::string buildSuccessResponse(const char* requestId, const JsonDocument& resultDoc) {
  JsonDocument doc;
  doc["v"] = PROTOCOL_VERSION;
  doc["type"] = "response";
  doc["id"] = requestId;
  doc["ok"] = true;
  doc["result"] = resultDoc.as<JsonVariantConst>();
  std::string out;
  serializeEnvelope(doc, out);
  return out;
}

std::string buildEventEnvelope(const char* eventName, const JsonDocument& dataDoc) {
  JsonDocument doc;
  doc["v"] = PROTOCOL_VERSION;
  doc["type"] = "event";
  doc["event"] = eventName;
  doc["data"] = dataDoc.as<JsonVariantConst>();
  std::string out;
  if (!serializeEnvelope(doc, out)) return std::string();
  return out;
}

std::string buildStateEvent(FirmwareState state) {
  JsonDocument data;
  data["state"] = stateToString(state);
  return buildEventEnvelope("device.state", data);
}

std::string buildProtocolErrorEvent(const char* code, const char* message) {
  JsonDocument data;
  JsonObject err = data["error"].to<JsonObject>();
  err["code"] = code;
  err["message"] = (message && message[0]) ? message : "Invalid protocol frame";
  return buildEventEnvelope("protocol.error", data);
}

std::string parseErrorToEvent(const FrameParseError& err) {
  const char* code = ERR_INVALID_MESSAGE;
  if (err.type == "INVALID_JSON") code = ERR_INVALID_JSON;
  else if (err.type == "MESSAGE_TOO_LARGE") code = ERR_MESSAGE_TOO_LARGE;
  else if (err.type == "INCOMPLETE_MESSAGE") code = ERR_INCOMPLETE_MESSAGE;
  return buildProtocolErrorEvent(code, err.message.c_str());
}

} // namespace mitten
