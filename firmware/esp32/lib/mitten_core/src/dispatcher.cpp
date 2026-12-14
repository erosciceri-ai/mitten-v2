#include "dispatcher.h"
#include "audio_utils.h"
#include "mitten_config.h"
#include "envelopes.h"
#include <ArduinoJson.h>
#include <cstring>
#include <vector>

namespace mitten {

FirmwareDispatcher::FirmwareDispatcher(
    EmitCallback emitCb,
    ISensorProvider* sensors,
    IProfileStorage* profileStorage,
    IAudioFS* audioFs,
    IAudioPlayer* audioPlayer)
    : emitCb_(std::move(emitCb)),
      sensors_(sensors),
      audioPlayer_(audioPlayer),
      state_([this](FirmwareState st) { emit(buildStateEvent(st)); }),
      sync_(profileStorage, &state_, [this](const std::string& ev) { emit(ev); }),
      audioStore_(audioFs, audioPlayer) {
  audioStore_.recover();
  sync_.loadStartupProfile();
  recognizer_.loadProfile(sync_.committedGestures());
}

void FirmwareDispatcher::emit(const std::string& ndjson) {
  if (ndjson.empty()) return;
  if (handlingRequest_) {
    pendingEvents_.push_back(ndjson);
  } else if (emitCb_) {
    emitCb_(ndjson);
  }
}

void FirmwareDispatcher::flushEvents() {
  std::vector<std::string> queued;
  queued.swap(pendingEvents_);
  for (const auto& ev : queued) {
    if (emitCb_) emitCb_(ev);
  }
}

void FirmwareDispatcher::enterError(const char* code, const std::string& message) {
  currentError_.code = code ? code : ERR_INTERNAL_ERROR;
  currentError_.message = message.empty() ? "Hardware error" : message;
  currentError_.present = true;
  state_.forceError();
}

bool FirmwareDispatcher::startup(uint32_t nowMs) {
  (void)nowMs;
  std::string err;
  bool ok = state_.startup(
      [this](std::string& e) -> bool {
        if (!sensors_) return true;
        return sensors_->calibrate(e);
      },
      err);
  if (!ok) {
    enterError(ERR_SENSOR_ERROR, err.empty() ? "Sensor calibration failed" : err);
    return false;
  }
  return true;
}

void FirmwareDispatcher::feedBytes(uint32_t nowMs, const uint8_t* data, size_t len) {
  if (!data || len == 0) return;
  std::vector<ParseItem> items;
  parser_.push(data, len, items);
  if (parser_.hasPending()) {
    if (!hasPendingFrame_) {
      hasPendingFrame_ = true;
    }
    pendingSinceMs_ = nowMs;
  } else {
    hasPendingFrame_ = false;
  }

  for (const auto& item : items) {
    if (item.isError) {
      if (handshakeCompatible_) {
        emit(parseErrorToEvent(item.error));
      }
      continue;
    }
    handleRawFrame(nowMs, item.rawJson);
  }
}

void FirmwareDispatcher::handleRawFrame(uint32_t nowMs, const std::string& rawJson) {
  JsonDocument doc;
  if (deserializeJson(doc, rawJson) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
    if (handshakeCompatible_) {
      emit(buildProtocolErrorEvent(ERR_INVALID_JSON, "Invalid JSON frame"));
    }
    return;
  }
  JsonObjectConst req = doc.as<JsonObjectConst>();
  std::string validErr;
  if (!validateRequestEnvelope(req, validErr)) {
    const char* rid = req["id"].is<const char*>() ? req["id"].as<const char*>() : nullptr;
    if (isValidRequestId(rid)) {
      emit(buildErrorResponse(rid, ERR_INVALID_MESSAGE, validErr.c_str()));
    } else if (handshakeCompatible_) {
      emit(buildProtocolErrorEvent(ERR_INVALID_MESSAGE, validErr.c_str()));
    }
    return;
  }

  std::string reqId = req["id"].as<const char*>();
  if (activeRequestIds_.count(reqId)) {
    emit(buildErrorResponse(reqId.c_str(), ERR_DUPLICATE_REQUEST_ID, "The request id is already active"));
    return;
  }

  activeRequestIds_.insert(reqId);
  handlingRequest_ = true;
  std::string response = dispatchValidRequest(nowMs, req);
  handlingRequest_ = false;

  if (!response.empty()) {
    // Uncorrelated protocol.error only emitted after compatible handshake
    emit(response);
  }
  flushEvents();

  if (reqId != captureRequestId_) {
    activeRequestIds_.erase(reqId);
  }
}

std::string FirmwareDispatcher::dispatchValidRequest(uint32_t nowMs, const JsonObjectConst& req) {
  const char* reqId = req["id"].as<const char*>();
  const char* cmd = req["command"].as<const char*>();
  JsonVariantConst payloadVar = req["payload"];

  if (std::strcmp(cmd, "device.handshake") == 0) {
    return handleHandshake(reqId, payloadVar);
  }
  if (!handshakeCompatible_) {
    return buildErrorResponse(reqId, ERR_HANDSHAKE_REQUIRED,
                              "A compatible device.handshake is required before this command");
  }
  int64_t protoVer = req["v"].as<int64_t>();
  if (protoVer != PROTOCOL_VERSION) {
    return buildErrorResponse(reqId, ERR_PROTOCOL_INCOMPATIBLE, "Protocol version is not supported");
  }
  if (std::strcmp(cmd, "device.status") == 0) {
    return handleStatus(reqId);
  }

  if (std::strcmp(cmd, "audio.play") == 0) {
    if (state_.current() == FirmwareState::ERROR_STATE) {
      return buildErrorResponse(reqId, ERR_INVALID_STATE, "Device requires restart");
    }
    JsonObjectConst payload = payloadVar.as<JsonObjectConst>();
    int track = payload["audioTrack"].as<int>();
    int32_t gid = payload["gestureId"].is<int32_t>() ? payload["gestureId"].as<int32_t>() : 0;
    if (track < 1 || track > 50) {
      return buildErrorResponse(reqId, ERR_INVALID_PAYLOAD, "audioTrack must be between 1 and 50");
    }
    bool played = triggerManualPlay(track, gid);
    JsonDocument res;
    res["played"] = played;
    res["audioTrack"] = track;
    res["gestureId"] = gid;
    return buildSuccessResponse(reqId, res);
  }

  bool isAudio = (std::strcmp(cmd, "audio.begin") == 0 || std::strcmp(cmd, "audio.chunk") == 0 ||
                  std::strcmp(cmd, "audio.commit") == 0 || std::strcmp(cmd, "audio.abort") == 0 ||
                  std::strcmp(cmd, "audio.status") == 0);
  bool isSync = (std::strcmp(cmd, "sync.begin") == 0 || std::strcmp(cmd, "sync.gesture") == 0 ||
                 std::strcmp(cmd, "sync.commit") == 0 || std::strcmp(cmd, "sync.abort") == 0);
  bool isCapture = (std::strcmp(cmd, "capture.start") == 0);
  bool isFunctional = isAudio || isSync || isCapture;

  if (isFunctional && state_.current() == FirmwareState::ERROR_STATE) {
    return buildErrorResponse(reqId, ERR_INVALID_STATE, "Device requires restart");
  }

  JsonObjectConst payload = payloadVar.as<JsonObjectConst>();
  if (isAudio) {
    return handleAudio(nowMs, reqId, cmd, payload);
  }

  if (isSync) {
    if (std::strcmp(cmd, "sync.begin") == 0) {
      if (state_.current() != FirmwareState::IDLE) {
        return functionalCommandError(reqId, cmd);
      }
      SyncResponse r = sync_.begin(nowMs, payload["syncId"], payload["profileId"],
                                   payload["profileRevision"], payload["gestureCount"]);
      return r.ok ? buildSuccessResponse(reqId, r.result)
                  : buildErrorResponse(reqId, r.errorCode.c_str(), r.errorMessage.c_str());
    }
    if (std::strcmp(cmd, "sync.gesture") == 0) {
      SyncResponse r = sync_.gesture(nowMs, payload["syncId"], payload["index"], payload["gesture"]);
      return r.ok ? buildSuccessResponse(reqId, r.result)
                  : buildErrorResponse(reqId, r.errorCode.c_str(), r.errorMessage.c_str());
    }
    if (std::strcmp(cmd, "sync.commit") == 0) {
      std::vector<GestureSlot> prevGestures = sync_.committedGestures();
      SyncResponse r = sync_.commit(payload["syncId"]);
      if (r.ok) {
        const auto& nextGestures = sync_.committedGestures();
        if (!prevGestures.empty()) {
          for (const auto& prev : prevGestures) {
            bool kept = false;
            for (const auto& cur : nextGestures) {
              if (cur.id == prev.id && cur.audioTrack == prev.audioTrack) {
                kept = true;
                break;
              }
            }
            if (!kept) {
              audioStore_.removeTrack(prev.audioTrack);
            }
          }
        }
        recognizer_.loadProfile(nextGestures);
        hasLastRecognized_ = false;
        candidateGestureId_ = 0;
        candidateStreak_ = 0;
        missStreak_ = 0;
        return buildSuccessResponse(reqId, r.result);
      }
      return buildErrorResponse(reqId, r.errorCode.c_str(), r.errorMessage.c_str());
    }
    if (std::strcmp(cmd, "sync.abort") == 0) {
      SyncResponse r = sync_.abort(payload["syncId"]);
      return r.ok ? buildSuccessResponse(reqId, r.result)
                  : buildErrorResponse(reqId, r.errorCode.c_str(), r.errorMessage.c_str());
    }
  }

  if (isCapture) {
    return handleCaptureStart(nowMs, reqId);
  }

  JsonDocument details;
  details["command"] = cmd;
  return buildErrorResponse(reqId, ERR_UNKNOWN_COMMAND, "Unknown command", &details);
}

std::string FirmwareDispatcher::handleHandshake(const char* reqId, const JsonVariantConst& payloadVar) {
  std::vector<std::string> errors;
  if (!payloadVar.is<JsonObjectConst>()) {
    errors.push_back("Handshake payload must be an object");
  } else {
    JsonObjectConst payload = payloadVar.as<JsonObjectConst>();
    if (!payload["client"].is<const char*>() || std::strcmp(payload["client"].as<const char*>(), EXPECTED_CLIENT) != 0) {
      errors.push_back("client must be \"MITTEN_WEB\"");
    }
    JsonVariantConst versionsVar = payload["supportedProtocolVersions"];
    if (!versionsVar.is<JsonArrayConst>() || versionsVar.as<JsonArrayConst>().size() == 0) {
      errors.push_back("supportedProtocolVersions must be a non-empty array");
    } else {
      JsonArrayConst versions = versionsVar.as<JsonArrayConst>();
      std::set<int64_t> seen;
      bool compat = false;
      for (JsonVariantConst v : versions) {
        if (v.is<bool>() || !v.is<int64_t>() || v.as<int64_t>() < 1) {
          errors.push_back("supportedProtocolVersions must contain positive integers");
          break;
        }
        int64_t num = v.as<int64_t>();
        if (seen.count(num)) {
          errors.push_back("supportedProtocolVersions must not contain duplicates");
          break;
        }
        seen.insert(num);
        if (num == PROTOCOL_VERSION) compat = true;
      }
      if (errors.empty()) {
        handshakeCompatible_ = compat;
      }
    }
  }

  if (!errors.empty()) {
    JsonDocument details;
    JsonArray arr = details["errors"].to<JsonArray>();
    for (const auto& e : errors) arr.add(e);
    return buildErrorResponse(reqId, ERR_INVALID_PAYLOAD, "Invalid device.handshake payload", &details);
  }

  return buildHandshakeResponse(reqId, state_.current());
}

std::string FirmwareDispatcher::handleStatus(const char* reqId) {
  const ProfileMeta* ap = sync_.hasActiveProfile() ? &sync_.activeProfile() : nullptr;
  ActiveSyncInfo activeSync;
  const ActiveSyncInfo* as = nullptr;
  if (state_.current() == FirmwareState::SYNCING && sync_.isActive()) {
    activeSync = sync_.getActiveSyncInfo();
    as = &activeSync;
  }
  const FirmwareErrorInfo* err = currentError_.present ? &currentError_ : nullptr;
  return buildStatusResponse(reqId, state_.current(), ap, as, err);
}

static bool isIntInRange(const JsonVariantConst& v, int64_t minVal, int64_t maxVal, int64_t& out) {
  if (v.is<bool>() || !v.is<int64_t>()) return false;
  out = v.as<int64_t>();
  return out >= minVal && out <= maxVal;
}

std::string FirmwareDispatcher::handleAudio(uint32_t nowMs, const char* reqId, const char* cmd, const JsonObjectConst& payload) {
  if (std::strcmp(cmd, "audio.begin") == 0) {
    if (state_.current() != FirmwareState::IDLE) return functionalCommandError(reqId, cmd);
  } else if (std::strcmp(cmd, "audio.status") == 0) {
    if (state_.current() != FirmwareState::IDLE && !audioActive_) return functionalCommandError(reqId, cmd);
  } else if (!audioActive_) {
    if (state_.current() == FirmwareState::CAPTURING || state_.current() == FirmwareState::SYNCING) {
      return buildErrorResponse(reqId, ERR_DEVICE_BUSY, "Another exclusive operation is in progress");
    }
    return buildErrorResponse(reqId, ERR_AUDIO_NO_UPLOAD, "There is no active audio upload");
  }

  std::vector<std::string> errors;
  int64_t track = 0;
  bool hasTrack = !payload["audioTrack"].isNull();
  if (std::strcmp(cmd, "audio.begin") == 0 || std::strcmp(cmd, "audio.chunk") == 0 ||
      std::strcmp(cmd, "audio.commit") == 0 || hasTrack) {
    if (!isIntInRange(payload["audioTrack"], 1, AUDIO_TRACKS, track)) {
      errors.push_back("audioTrack must be an integer between 1 and 50");
    }
  }

  int64_t sizeBytes = 0;
  int64_t crc32 = 0;
  if (std::strcmp(cmd, "audio.begin") == 0) {
    if (!isIntInRange(payload["sizeBytes"], AUDIO_MIN_TRACK_BYTES, AUDIO_MAX_TRACK_BYTES, sizeBytes)) {
      errors.push_back("sizeBytes must be an integer between 45 and 524288");
    }
    if (!isIntInRange(payload["crc32"], 0, 0xFFFFFFFFLL, crc32)) {
      errors.push_back("crc32 must be an unsigned 32-bit integer");
    }
  }

  int64_t offset = 0;
  std::vector<uint8_t> decoded;
  if (std::strcmp(cmd, "audio.chunk") == 0) {
    if (!isIntInRange(payload["offset"], 0, AUDIO_MAX_TRACK_BYTES, offset)) {
      errors.push_back("offset must be a non-negative integer");
    }
    if (!payload["data"].is<const char*>() ||
        !decodeStrictBase64(payload["data"].as<const char*>(), AUDIO_CHUNK_MAX_BYTES, decoded)) {
      errors.push_back("data must be canonical base64 of 1 to 3072 bytes");
    }
  }

  if (!errors.empty()) {
    JsonDocument details;
    JsonArray arr = details["errors"].to<JsonArray>();
    for (const auto& e : errors) arr.add(e);
    return buildErrorResponse(reqId, ERR_INVALID_PAYLOAD, "Invalid audio payload", &details);
  }

  const char* settleCause = "audio.failed";
  std::string resp;
  AudioStoreError err;

  if (std::strcmp(cmd, "audio.begin") == 0) {
    err = audioStore_.begin(nowMs, static_cast<int>(track), static_cast<uint32_t>(sizeBytes), static_cast<uint32_t>(crc32));
    if (err.ok) {
      state_.transition(FirmwareState::SYNCING, "audio.begin");
      audioActive_ = true;
      JsonDocument res;
      res["audioTrack"] = track;
      res["offset"] = 0;
      res["chunkMaxBytes"] = AUDIO_CHUNK_MAX_BYTES;
      res["idleTimeoutMs"] = AUDIO_UPLOAD_TIMEOUT_MS;
      resp = buildSuccessResponse(reqId, res);
    }
  } else if (std::strcmp(cmd, "audio.chunk") == 0) {
    uint32_t nextOff = 0;
    err = audioStore_.chunk(nowMs, static_cast<int>(track), static_cast<uint32_t>(offset),
                            decoded.data(), decoded.size(), nextOff);
    if (err.ok) {
      JsonDocument res;
      res["audioTrack"] = track;
      res["offset"] = nextOff;
      resp = buildSuccessResponse(reqId, res);
    }
  } else if (std::strcmp(cmd, "audio.commit") == 0) {
    uint32_t finalSize = 0;
    err = audioStore_.commit(static_cast<int>(track), finalSize);
    settleCause = "audio.commit";
    if (err.ok) {
      JsonDocument res;
      res["audioTrack"] = track;
      res["sizeBytes"] = finalSize;
      resp = buildSuccessResponse(reqId, res);
    }
  } else if (std::strcmp(cmd, "audio.abort") == 0) {
    audioStore_.abort();
    settleCause = "audio.abort";
    JsonDocument res;
    res["aborted"] = true;
    resp = buildSuccessResponse(reqId, res);
  } else {
    auto list = audioStore_.summary(hasTrack ? static_cast<int>(track) : 0);
    JsonDocument res;
    JsonArray tracks = res["tracks"].to<JsonArray>();
    for (const auto& item : list) {
      JsonObject obj = tracks.add<JsonObject>();
      obj["audioTrack"] = item.track;
      obj["sizeBytes"] = item.sizeBytes;
      if (item.hasCrc32) obj["crc32"] = item.crc32;
    }
    resp = buildSuccessResponse(reqId, res);
  }

  if (!err.ok) {
    JsonDocument details;
    if (err.hasMaxBytes) details["maxBytes"] = err.maxBytes;
    if (err.hasOffset) details["offset"] = err.expectedOffset;
    resp = buildErrorResponse(reqId, err.code.c_str(), err.message.c_str(),
                              details.isNull() ? nullptr : &details);
  }

  audioSettle(settleCause);
  return resp;
}

void FirmwareDispatcher::audioSettle(const char* cause) {
  if (audioActive_ && !audioStore_.isUploading()) {
    audioActive_ = false;
    state_.transition(FirmwareState::IDLE, cause);
  }
}

std::string FirmwareDispatcher::handleCaptureStart(uint32_t nowMs, const char* reqId) {
  if (state_.current() != FirmwareState::IDLE) {
    return functionalCommandError(reqId, "capture.start");
  }
  if (!capture_.start(nowMs, CaptureConfig{})) {
    return buildErrorResponse(reqId, ERR_DEVICE_BUSY, "Capture already in progress");
  }

  captureLastEmittedPhase_ = CapturePhase::IDLE;
  hasLastCaptureSample_ = false;
  captureRequestId_ = reqId;
  state_.transition(FirmwareState::CAPTURING, "capture.start");

  JsonDocument res;
  res["accepted"] = true;
  res["operationTimeoutMs"] = CAPTURE_OPERATION_TIMEOUT_MS;
  return buildSuccessResponse(reqId, res);
}

std::string FirmwareDispatcher::functionalCommandError(const char* reqId, const char* cmd) const {
  FirmwareState cur = state_.current();
  if (cur == FirmwareState::CAPTURING || cur == FirmwareState::SYNCING) {
    return buildErrorResponse(reqId, ERR_DEVICE_BUSY, "Another exclusive operation is in progress");
  }
  std::string msg = std::string(cmd) + " is not allowed in state " + stateToString(cur);
  return buildErrorResponse(reqId, ERR_INVALID_STATE, msg.c_str());
}

void FirmwareDispatcher::emitCaptureProgressIfChanged() {
  CapturePhase ph = capture_.phase();
  if ((ph == CapturePhase::PREPARING || ph == CapturePhase::RECORDING || ph == CapturePhase::PROCESSING) &&
      ph != captureLastEmittedPhase_) {
    captureLastEmittedPhase_ = ph;
    JsonDocument data;
    data["requestId"] = captureRequestId_;
    data["phase"] = capturePhaseToString(ph);
    data["progress"] = 0;
    emit(buildEventEnvelope("capture.progress", data));
  }
}

void FirmwareDispatcher::updateCapture(uint32_t nowMs) {
  emitCaptureProgressIfChanged();
  capture_.update(nowMs);
  emitCaptureProgressIfChanged();

  if (capture_.phase() == CapturePhase::RECORDING &&
      (!hasLastCaptureSample_ || (nowMs - lastCaptureSampleMs_ >= capture_.config().samplingPeriodMs))) {
    if (!sensors_) {
      JsonDocument data;
      data["requestId"] = captureRequestId_;
      JsonObject err = data["error"].to<JsonObject>();
      err["code"] = ERR_SENSOR_ERROR;
      err["message"] = "Sensors are not configured";
      emit(buildEventEnvelope("capture.failed", data));
      activeRequestIds_.erase(captureRequestId_);
      captureRequestId_.clear();
      capture_.abort();
      state_.transition(FirmwareState::IDLE, "capture.failed");
      return;
    }
    SensorSample sample{};
    std::string sensorErr;
    if (!sensors_->captureSample(sample, sensorErr)) {
      JsonDocument data;
      data["requestId"] = captureRequestId_;
      JsonObject err = data["error"].to<JsonObject>();
      err["code"] = ERR_SENSOR_ERROR;
      err["message"] = sensorErr.empty() ? "Sensor capture failed" : sensorErr;
      emit(buildEventEnvelope("capture.failed", data));
      activeRequestIds_.erase(captureRequestId_);
      captureRequestId_.clear();
      capture_.abort();
      state_.transition(FirmwareState::IDLE, "capture.failed");
      return;
    }
    capture_.processSample(nowMs, sample);
    lastCaptureSampleMs_ = nowMs;
    hasLastCaptureSample_ = true;
    emitCaptureProgressIfChanged();
  }

  CapturePhase ph = capture_.phase();
  if (ph != CapturePhase::COMPLETED && ph != CapturePhase::FAILED) {
    return;
  }

  bool failed = (ph == CapturePhase::FAILED);
  std::string ev;
  if (!failed) {
    JsonDocument eventData;
    eventData["requestId"] = captureRequestId_;
    JsonDocument payloadData;
    capture_.buildCompletedData(payloadData);
    eventData["data"] = payloadData.as<JsonVariantConst>();
    ev = buildEventEnvelope("capture.completed", eventData);
    if (ev.empty() || (ev.size() - 1 + 420 > BOOTSTRAP_MAX_MESSAGE_BYTES)) {
      failed = true;
      JsonDocument failData;
      failData["requestId"] = captureRequestId_;
      JsonObject err = failData["error"].to<JsonObject>();
      err["code"] = ERR_MESSAGE_TOO_LARGE;
      err["message"] = "MESSAGE_TOO_LARGE";
      ev = buildEventEnvelope("capture.failed", failData);
    }
  } else {
    JsonDocument failData;
    failData["requestId"] = captureRequestId_;
    JsonObject err = failData["error"].to<JsonObject>();
    err["code"] = ERR_CAPTURE_FAILED;
    err["message"] = capture_.error().empty() ? "CAPTURE_FAILED" : capture_.error();
    ev = buildEventEnvelope("capture.failed", failData);
  }

  emit(ev);
  activeRequestIds_.erase(captureRequestId_);
  captureRequestId_.clear();
  capture_.abort();
  state_.transition(FirmwareState::IDLE, failed ? "capture.failed" : "capture.completed");
}

bool FirmwareDispatcher::triggerManualPlay(int audioTrack, int32_t gestureId) {
  if (audioTrack < 1 || audioTrack > 50) return false;
  int32_t resolvedId = gestureId;
  if (resolvedId <= 0) {
    for (const auto& g : recognizer_.gestures()) {
      if (g.audioTrack == audioTrack) {
        resolvedId = g.id;
        break;
      }
    }
  }
  bool ok = false;
  if (audioPlayer_) {
    ok = audioPlayer_->requestTrack(audioTrack);
  }
  if (handshakeCompatible_ && resolvedId > 0) {
    RecognitionResult synthetic{};
    synthetic.matched = true;
    synthetic.gestureId = resolvedId;
    synthetic.audioTrack = audioTrack;
    synthetic.confidence = 1.0;
    emit(recognizer_.toEvent(synthetic));
  }
  return ok;
}

void FirmwareDispatcher::update(uint32_t nowMs) {
  if (hasPendingFrame_ && parser_.hasPending() && (nowMs - pendingSinceMs_ >= FRAME_INCOMPLETE_TIMEOUT_MS)) {
    FrameParseError ferr;
    if (parser_.discardIncomplete(ferr) && handshakeCompatible_) {
      emit(parseErrorToEvent(ferr));
    }
    hasPendingFrame_ = false;
  }

  audioStore_.tick(nowMs);
  audioSettle("audio.failed");

  if (state_.current() == FirmwareState::SYNCING && !audioActive_) {
    sync_.checkTimeout(nowMs);
  }

  if (state_.current() == FirmwareState::CAPTURING && !captureRequestId_.empty()) {
    updateCapture(nowMs);
    return;
  }

  if (autoRecognitionEnabled_ && state_.current() == FirmwareState::IDLE && sensors_ != nullptr) {
    bool isPlaying = (audioPlayer_ && audioPlayer_->isPlaying());
    if (isPlaying) {
      wasPlayingAudio_ = true;
      candidateStreak_ = 0;
      return;
    }
    if (wasPlayingAudio_) {
      wasPlayingAudio_ = false;
      recognitionCooldownUntilMs_ = nowMs + 600;
    }
    if (recognitionCooldownUntilMs_ != 0 &&
        static_cast<int32_t>(nowMs - recognitionCooldownUntilMs_) < 0) {
      return;
    }
    recognitionCooldownUntilMs_ = 0;

    if (!hasLastRecognitionTick_ || (nowMs - lastRecognitionMs_ >= 100)) {
      lastRecognitionMs_ = nowMs;
      hasLastRecognitionTick_ = true;
      SensorSample sample{};
      std::string err;
      if (!sensors_->captureSample(sample, err)) {
        enterError(ERR_SENSOR_ERROR, err.empty() ? "Sensor read failed" : err);
        return;
      }
      RecognitionResult res = recognizer_.recognize(sample);
      if (res.matched) {
        missStreak_ = 0;
        if (res.gestureId == candidateGestureId_) {
          if (candidateStreak_ < 255) candidateStreak_++;
        } else {
          candidateGestureId_ = res.gestureId;
          candidateStreak_ = 1;
        }

        // Require 3 consecutive matching ticks (~300ms steady pose) to reject transient glitches
        if (candidateStreak_ >= 3) {
          if (!hasLastRecognized_ || res.gestureId != lastRecognizedId_) {
            if (audioPlayer_ && res.audioTrack > 0) {
              audioPlayer_->requestTrack(res.audioTrack);
            }
            if (handshakeCompatible_) {
              emit(recognizer_.toEvent(res));
            }
            lastRecognizedId_ = res.gestureId;
            hasLastRecognized_ = true;
          }
        }
      } else {
        candidateGestureId_ = 0;
        candidateStreak_ = 0;
        if (hasLastRecognized_) {
          if (missStreak_ < 255) missStreak_++;
          // Require 3 consecutive non-matching ticks (~300ms) before re-arming
          if (missStreak_ >= 3) {
            hasLastRecognized_ = false;
            missStreak_ = 0;
          }
        }
      }
    }
  }
}

} // namespace mitten
