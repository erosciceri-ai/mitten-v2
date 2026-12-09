#pragma once

#include <ArduinoJson.h>
#include <string>
#include "mitten_config.h"
#include "framing.h"
#include "mitten_types.h"

namespace mitten {

bool isValidRequestId(const char* id);
bool isValidRevision(const char* rev);
bool validateRequestEnvelope(const JsonObjectConst& obj, std::string& errorOut);

std::string buildHandshakeResponse(const char* requestId, FirmwareState state);
std::string buildStatusResponse(
    const char* requestId,
    FirmwareState state,
    const ProfileMeta* activeProfile,
    const ActiveSyncInfo* activeSync,
    const FirmwareErrorInfo* error);
std::string buildErrorResponse(
    const char* requestId,
    const char* code,
    const char* message,
    const JsonDocument* details = nullptr);
std::string buildSuccessResponse(const char* requestId, const JsonDocument& resultDoc);

std::string buildEventEnvelope(const char* eventName, const JsonDocument& dataDoc);
std::string buildStateEvent(FirmwareState state);
std::string buildProtocolErrorEvent(const char* code, const char* message);
std::string parseErrorToEvent(const FrameParseError& err);

bool serializeEnvelope(const JsonDocument& doc, std::string& outNdjson);

} // namespace mitten
