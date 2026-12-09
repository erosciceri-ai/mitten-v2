#pragma once

#include <cstdint>
#include <cstddef>

namespace mitten {

constexpr int PROTOCOL_VERSION = 2;
constexpr const char* FIRMWARE_VERSION = "2.0.0";
constexpr const char* DEVICE_NAME = "MITTEN";
constexpr const char* EXPECTED_CLIENT = "MITTEN_WEB";

constexpr size_t BOOTSTRAP_MAX_MESSAGE_BYTES = 8192;
constexpr size_t MAX_GESTURES = 50;
constexpr size_t PROFILE_REVISION_MAX_LENGTH = 128;

// Timeouts (ms)
constexpr uint32_t HANDSHAKE_TIMEOUT_MS = 5000;
constexpr uint32_t RESPONSE_TIMEOUT_MS = 5000;
constexpr uint32_t FRAME_INCOMPLETE_TIMEOUT_MS = 5000;
constexpr uint32_t CAPTURE_OPERATION_TIMEOUT_MS = 15000;
constexpr uint32_t SYNC_IDLE_TIMEOUT_MS = 10000;
constexpr uint32_t AUDIO_UPLOAD_TIMEOUT_MS = 30000;

// Capture defaults
constexpr size_t CAPTURE_DEFAULT_SAMPLE_COUNT = 50;
constexpr uint32_t CAPTURE_DEFAULT_SAMPLING_PERIOD_MS = 20;
constexpr uint32_t CAPTURE_PREPARING_DURATION_MS = 1000;

// Audio limits
constexpr int AUDIO_TRACKS = 50;
constexpr size_t AUDIO_CHUNK_MAX_BYTES = 3072;
constexpr size_t AUDIO_MIN_TRACK_BYTES = 45;
constexpr size_t AUDIO_MAX_TRACK_BYTES = 524288;
constexpr size_t AUDIO_SPACE_MARGIN_BYTES = 65536;
constexpr uint32_t AUDIO_SAMPLE_RATE_HZ = 16000;

// Gesture limits
constexpr int32_t GESTURE_ID_MIN = 1;
constexpr int32_t GESTURE_ID_MAX = 2147483647;
constexpr size_t GESTURE_NAME_MAX_CODEPOINTS = 60;
constexpr int FLEX_VALUE_MIN = 0;
constexpr int FLEX_VALUE_MAX = 4095;
constexpr double MPU_VALUE_MIN = -180.0;
constexpr double MPU_VALUE_MAX = 180.0;

// Protocol error codes (35 canonical codes)
constexpr const char* ERR_INVALID_JSON = "INVALID_JSON";
constexpr const char* ERR_INVALID_MESSAGE = "INVALID_MESSAGE";
constexpr const char* ERR_MESSAGE_TOO_LARGE = "MESSAGE_TOO_LARGE";
constexpr const char* ERR_INCOMPLETE_MESSAGE = "INCOMPLETE_MESSAGE";

constexpr const char* ERR_UNKNOWN_COMMAND = "UNKNOWN_COMMAND";
constexpr const char* ERR_DUPLICATE_REQUEST_ID = "DUPLICATE_REQUEST_ID";
constexpr const char* ERR_HANDSHAKE_REQUIRED = "HANDSHAKE_REQUIRED";
constexpr const char* ERR_PROTOCOL_INCOMPATIBLE = "PROTOCOL_INCOMPATIBLE";
constexpr const char* ERR_INVALID_PAYLOAD = "INVALID_PAYLOAD";
constexpr const char* ERR_INVALID_STATE = "INVALID_STATE";
constexpr const char* ERR_DEVICE_BUSY = "DEVICE_BUSY";

constexpr const char* ERR_PROFILE_TOO_LARGE = "PROFILE_TOO_LARGE";
constexpr const char* ERR_GESTURE_INVALID = "GESTURE_INVALID";
constexpr const char* ERR_DUPLICATE_GESTURE_ID = "DUPLICATE_GESTURE_ID";
constexpr const char* ERR_SYNC_NOT_ACTIVE = "SYNC_NOT_ACTIVE";
constexpr const char* ERR_SYNC_ID_MISMATCH = "SYNC_ID_MISMATCH";
constexpr const char* ERR_SYNC_SEQUENCE_INVALID = "SYNC_SEQUENCE_INVALID";
constexpr const char* ERR_SYNC_INCOMPLETE = "SYNC_INCOMPLETE";
constexpr const char* ERR_SYNC_TIMEOUT = "SYNC_TIMEOUT";
constexpr const char* ERR_SYNC_FAILED = "SYNC_FAILED";

constexpr const char* ERR_AUDIO_INVALID_TRACK = "AUDIO_INVALID_TRACK";
constexpr const char* ERR_AUDIO_TOO_LARGE = "AUDIO_TOO_LARGE";
constexpr const char* ERR_AUDIO_BAD_CHUNK = "AUDIO_BAD_CHUNK";
constexpr const char* ERR_AUDIO_BAD_OFFSET = "AUDIO_BAD_OFFSET";
constexpr const char* ERR_AUDIO_NO_UPLOAD = "AUDIO_NO_UPLOAD";
constexpr const char* ERR_AUDIO_BUSY = "AUDIO_BUSY";
constexpr const char* ERR_AUDIO_NO_SPACE = "AUDIO_NO_SPACE";
constexpr const char* ERR_AUDIO_INTEGRITY = "AUDIO_INTEGRITY";
constexpr const char* ERR_AUDIO_INVALID_WAV = "AUDIO_INVALID_WAV";
constexpr const char* ERR_AUDIO_UNAVAILABLE = "AUDIO_UNAVAILABLE";
constexpr const char* ERR_AUDIO_IO = "AUDIO_IO";

constexpr const char* ERR_CAPTURE_FAILED = "CAPTURE_FAILED";
constexpr const char* ERR_SENSOR_ERROR = "SENSOR_ERROR";
constexpr const char* ERR_STORAGE_ERROR = "STORAGE_ERROR";
constexpr const char* ERR_INTERNAL_ERROR = "INTERNAL_ERROR";

} // namespace mitten
