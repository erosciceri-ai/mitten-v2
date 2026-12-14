#include "littlefs_storage.h"
#include "validation.h"
#include <ArduinoJson.h>
#include <LittleFS.h>

namespace mitten_esp32 {

static const char* PROFILE_PATH = "/gestures.json";
static const char* PROFILE_TMP = "/gestures.json.tmp";
static const char* PROFILE_BAK = "/gestures.json.bak";
static const char* STAGING_PATH = "/gestures.staging";
static const char* WIFI_PATH = "/wifi.json";
static const char* WIFI_TMP = "/wifi.json.tmp";
static const char* RELAY_PATH = "/relay.json";
static const char* RELAY_TMP = "/relay.json.tmp";

bool LittleFsStorage::begin() {
  mounted_ = LittleFS.begin(true);
  return mounted_;
}

static std::string stripSamplesArray(const std::string& raw) {
  size_t k = raw.find("\"samples\"");
  if (k == std::string::npos) return raw;
  size_t s = raw.find('[', k + 9);
  if (s == std::string::npos) return raw;
  int depth = 0;
  for (size_t i = s; i < raw.size(); ++i) {
    if (raw[i] == '[') depth++;
    else if (raw[i] == ']') {
      depth--;
      if (depth == 0) {
        return raw.substr(0, s) + "[]" + raw.substr(i + 1);
      }
    }
  }
  return raw;
}

bool LittleFsStorage::parseGestureLineSummaryOnly(const std::string& rawLine, mitten::GestureSlot& slotOut) {
  std::string trimmed = stripSamplesArray(rawLine);
  JsonDocument doc;
  if (deserializeJson(doc, trimmed) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
    return false;
  }
  JsonObjectConst g = doc.as<JsonObjectConst>();
  if (!g["id"].is<int32_t>() || !g["audioTrack"].is<int>()) return false;
  slotOut.id = g["id"].as<int32_t>();
  slotOut.audioTrack = g["audioTrack"].as<int>();
  slotOut.name = g["name"].is<const char*>() ? g["name"].as<const char*>() : "";

  JsonObjectConst summary = g["data"]["summary"].as<JsonObjectConst>();
  if (summary.isNull()) return false;
  const char* keys[3] = {"min", "max", "mean"};
  double* dests[3] = {slotOut.summary.min, slotOut.summary.max, slotOut.summary.mean};
  for (int k = 0; k < 3; ++k) {
    JsonArrayConst arr = summary[keys[k]].as<JsonArrayConst>();
    if (arr.isNull() || arr.size() != 7) {
      if (k == 2) continue; // mean optional on compact preload stubs
      return false;
    }
    for (int i = 0; i < 7; ++i) {
      dests[k][i] = arr[i].as<double>();
    }
  }
  return slotOut.id >= 1 && slotOut.audioTrack >= 1 && slotOut.audioTrack <= 50;
}

bool LittleFsStorage::readProfileFile(const char* path, mitten::ProfileMeta& metaOut, std::vector<mitten::GestureSlot>& slotsOut) {
  slotsOut.clear();
  metaOut = mitten::ProfileMeta{};
  if (!mounted_ || !LittleFS.exists(path)) return false;

  File f = LittleFS.open(path, FILE_READ);
  if (!f) return false;

  String firstLine = f.readStringUntil('\n');
  firstLine.trim();
  if (firstLine.endsWith("[")) {
    // NDJSON streaming profile format (matches MicroPython gestures.json and C++ commit output)
    std::string headerJson = std::string(firstLine.c_str()) + "]}";
    JsonDocument hdrDoc;
    if (deserializeJson(hdrDoc, headerJson) != DeserializationError::Ok ||
        hdrDoc["version"].as<int>() != 1 ||
        !hdrDoc["profileId"].is<const char*>() ||
        !hdrDoc["profileRevision"].is<const char*>() ||
        !hdrDoc["gestureCount"].is<int>()) {
      f.close();
      return false;
    }
    metaOut.profileId = hdrDoc["profileId"].as<const char*>();
    metaOut.profileRevision = hdrDoc["profileRevision"].as<const char*>();
    metaOut.gestureCount = hdrDoc["gestureCount"].as<int>();

    while (f.available()) {
      String line = f.readStringUntil('\n');
      line.trim();
      if (line.isEmpty() || line == "]}" || line == "]") break;
      std::string s(line.c_str());
      if (!s.empty() && s.front() == ',') s.erase(s.begin());
      mitten::GestureSlot slot{};
      if (!parseGestureLineSummaryOnly(s, slot)) {
        f.close();
        slotsOut.clear();
        return false;
      }
      slotsOut.push_back(slot);
    }
    f.close();
    if (static_cast<int>(slotsOut.size()) != metaOut.gestureCount) {
      slotsOut.clear();
      return false;
    }
    metaOut.valid = true;
    return true;
  }

  // Fallback for single-line/pretty JSON profile files
  f.seek(0);
  JsonDocument fullDoc;
  DeserializationError err = deserializeJson(fullDoc, f);
  f.close();
  if (err != DeserializationError::Ok || fullDoc["version"].as<int>() != 1 ||
      !fullDoc["profileId"].is<const char*>() || !fullDoc["profileRevision"].is<const char*>() ||
      !fullDoc["gestures"].is<JsonArrayConst>()) {
    return false;
  }
  metaOut.profileId = fullDoc["profileId"].as<const char*>();
  metaOut.profileRevision = fullDoc["profileRevision"].as<const char*>();
  metaOut.gestureCount = fullDoc["gestureCount"].as<int>();
  for (JsonObjectConst g : fullDoc["gestures"].as<JsonArrayConst>()) {
    mitten::GestureSlot slot{};
    slot.id = g["id"].as<int32_t>();
    slot.audioTrack = g["audioTrack"].as<int>();
    JsonObjectConst summary = g["data"]["summary"].as<JsonObjectConst>();
    if (summary.isNull()) return false;
    for (int i = 0; i < 7; ++i) {
      slot.summary.min[i] = summary["min"][i].as<double>();
      slot.summary.max[i] = summary["max"][i].as<double>();
      slot.summary.mean[i] = summary["mean"][i].as<double>();
    }
    slotsOut.push_back(slot);
  }
  if (static_cast<int>(slotsOut.size()) != metaOut.gestureCount) {
    slotsOut.clear();
    return false;
  }
  metaOut.valid = true;
  return true;
}

bool LittleFsStorage::loadProfile(mitten::ProfileMeta& metaOut, std::vector<mitten::GestureSlot>& slotsOut) {
  if (!mounted_) return false;
  removeStaging();
  if (readProfileFile(PROFILE_PATH, metaOut, slotsOut)) {
    if (LittleFS.exists(PROFILE_TMP)) LittleFS.remove(PROFILE_TMP);
    if (LittleFS.exists(PROFILE_BAK)) LittleFS.remove(PROFILE_BAK);
    return true;
  }
  const char* backups[2] = {PROFILE_BAK, PROFILE_TMP};
  for (const char* b : backups) {
    if (readProfileFile(b, metaOut, slotsOut)) {
      if (LittleFS.exists(PROFILE_PATH)) LittleFS.remove(PROFILE_PATH);
      LittleFS.rename(b, PROFILE_PATH);
      if (LittleFS.exists(PROFILE_TMP)) LittleFS.remove(PROFILE_TMP);
      if (LittleFS.exists(PROFILE_BAK)) LittleFS.remove(PROFILE_BAK);
      return true;
    }
  }
  if (LittleFS.exists(PROFILE_TMP)) LittleFS.remove(PROFILE_TMP);
  return false;
}

bool LittleFsStorage::stagingExists() {
  return mounted_ && LittleFS.exists(STAGING_PATH);
}

bool LittleFsStorage::beginStaging(const std::string& headerJsonLine) {
  if (!mounted_) return false;
  File f = LittleFS.open(STAGING_PATH, FILE_WRITE);
  if (!f) return false;
  size_t w1 = f.write(reinterpret_cast<const uint8_t*>(headerJsonLine.data()), headerJsonLine.size());
  size_t w2 = f.write('\n');
  f.close();
  return w1 == headerJsonLine.size() && w2 == 1;
}

bool LittleFsStorage::appendStagingLine(const std::string& gestureJsonLine) {
  if (!mounted_) return false;
  File f = LittleFS.open(STAGING_PATH, FILE_APPEND);
  if (!f) return false;
  size_t w1 = f.write(reinterpret_cast<const uint8_t*>(gestureJsonLine.data()), gestureJsonLine.size());
  size_t w2 = f.write('\n');
  f.close();
  return w1 == gestureJsonLine.size() && w2 == 1;
}

void LittleFsStorage::removeStaging() {
  if (mounted_ && LittleFS.exists(STAGING_PATH)) {
    LittleFS.remove(STAGING_PATH);
  }
}

bool LittleFsStorage::promoteStagingToProfile(const mitten::ProfileMeta& meta, std::vector<mitten::GestureSlot>& slotsOut) {
  slotsOut.clear();
  if (!mounted_ || !LittleFS.exists(STAGING_PATH)) return false;

  File src = LittleFS.open(STAGING_PATH, FILE_READ);
  if (!src) return false;
  File dst = LittleFS.open(PROFILE_TMP, FILE_WRITE);
  if (!dst) {
    src.close();
    return false;
  }

  String hdrLine = src.readStringUntil('\n');
  hdrLine.trim();
  JsonDocument hdrDoc;
  if (deserializeJson(hdrDoc, hdrLine) != DeserializationError::Ok ||
      hdrDoc["profileId"].as<String>() != meta.profileId.c_str() ||
      hdrDoc["profileRevision"].as<String>() != meta.profileRevision.c_str() ||
      hdrDoc["expectedGestureCount"].as<int>() != meta.gestureCount) {
    src.close();
    dst.close();
    LittleFS.remove(PROFILE_TMP);
    return false;
  }

  JsonDocument outHdr;
  outHdr["version"] = 1;
  outHdr["profileId"] = meta.profileId;
  outHdr["profileRevision"] = meta.profileRevision;
  outHdr["gestureCount"] = meta.gestureCount;
  std::string outHdrStr;
  serializeJson(outHdr, outHdrStr);
  // Strip trailing '}' and append ',"gestures":[' so format matches streaming reader
  if (outHdrStr.empty() || outHdrStr.back() != '}') {
    src.close();
    dst.close();
    LittleFS.remove(PROFILE_TMP);
    return false;
  }
  outHdrStr.pop_back();
  outHdrStr += ",\"gestures\":[\n";
  dst.write(reinterpret_cast<const uint8_t*>(outHdrStr.data()), outHdrStr.size());

  int writtenCount = 0;
  uint8_t copyBuf[512];
  while (src.available()) {
    String gLine = src.readStringUntil('\n');
    gLine.trim();
    if (gLine.isEmpty()) continue;
    std::string gs(gLine.c_str());
    mitten::GestureSlot slot{};
    if (!parseGestureLineSummaryOnly(gs, slot)) {
      src.close();
      dst.close();
      LittleFS.remove(PROFILE_TMP);
      return false;
    }
    slotsOut.push_back(slot);
    if (writtenCount > 0) dst.write(',');
    dst.write(reinterpret_cast<const uint8_t*>(gs.data()), gs.size());
    dst.write('\n');
    writtenCount++;
  }
  (void)copyBuf;

  src.close();
  if (writtenCount != meta.gestureCount) {
    dst.close();
    LittleFS.remove(PROFILE_TMP);
    slotsOut.clear();
    return false;
  }
  dst.write(reinterpret_cast<const uint8_t*>("]}\n"), 3);
  dst.close();

  if (LittleFS.exists(PROFILE_PATH)) {
    if (LittleFS.exists(PROFILE_BAK)) LittleFS.remove(PROFILE_BAK);
    LittleFS.rename(PROFILE_PATH, PROFILE_BAK);
  }
  if (!LittleFS.rename(PROFILE_TMP, PROFILE_PATH)) {
    return false;
  }
  if (LittleFS.exists(PROFILE_BAK)) LittleFS.remove(PROFILE_BAK);
  if (LittleFS.exists(STAGING_PATH)) LittleFS.remove(STAGING_PATH);
  return true;
}

WifiCredentials LittleFsStorage::loadWifi() {
  WifiCredentials out;
  if (!mounted_) return out;
  const char* paths[2] = {WIFI_PATH, WIFI_TMP};
  for (const char* p : paths) {
    if (!LittleFS.exists(p)) continue;
    File f = LittleFS.open(p, FILE_READ);
    if (!f) continue;
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, f);
    f.close();
    if (err == DeserializationError::Ok && doc["ssid"].is<const char*>()) {
      const char* ssid = doc["ssid"].as<const char*>();
      if (ssid && ssid[0]) {
        out.ssid = ssid;
        out.password = doc["password"].is<const char*>() ? doc["password"].as<const char*>() : "";
        out.valid = true;
        return out;
      }
    }
  }
  return out;
}

bool LittleFsStorage::saveWifi(const std::string& ssid, const std::string& password) {
  if (!mounted_) return false;
  File f = LittleFS.open(WIFI_TMP, FILE_WRITE);
  if (!f) return false;
  JsonDocument doc;
  doc["ssid"] = ssid;
  doc["password"] = password;
  serializeJson(doc, f);
  f.close();
  LittleFS.remove(WIFI_PATH);
  return LittleFS.rename(WIFI_TMP, WIFI_PATH);
}

void LittleFsStorage::forgetWifi() {
  if (!mounted_) return;
  LittleFS.remove(WIFI_PATH);
  LittleFS.remove(WIFI_TMP);
}

RelayAuthData LittleFsStorage::loadRelay() {
  RelayAuthData out;
  if (!mounted_) return out;
  const char* paths[2] = {RELAY_PATH, RELAY_TMP};
  for (const char* p : paths) {
    if (!LittleFS.exists(p)) continue;
    File f = LittleFS.open(p, FILE_READ);
    if (!f) continue;
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, f);
    f.close();
    if (err == DeserializationError::Ok && doc.is<JsonObjectConst>()) {
      if (doc["pairCode"].is<const char*>()) out.pairCode = doc["pairCode"].as<const char*>();
      if (doc["deviceToken"].is<const char*>()) out.deviceToken = doc["deviceToken"].as<const char*>();
      return out;
    }
  }
  return out;
}

bool LittleFsStorage::saveRelay(const RelayAuthData& data) {
  if (!mounted_) return false;
  if (data.pairCode.empty() && data.deviceToken.empty()) {
    clearRelay();
    return true;
  }
  File f = LittleFS.open(RELAY_TMP, FILE_WRITE);
  if (!f) return false;
  JsonDocument doc;
  if (!data.pairCode.empty()) doc["pairCode"] = data.pairCode;
  if (!data.deviceToken.empty()) doc["deviceToken"] = data.deviceToken;
  serializeJson(doc, f);
  f.close();
  LittleFS.remove(RELAY_PATH);
  return LittleFS.rename(RELAY_TMP, RELAY_PATH);
}

void LittleFsStorage::clearRelay() {
  if (!mounted_) return;
  LittleFS.remove(RELAY_PATH);
  LittleFS.remove(RELAY_TMP);
}

} // namespace mitten_esp32
