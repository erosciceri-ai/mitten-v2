#include <unity.h>
#include <ArduinoJson.h>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "audio_store.h"
#include "audio_utils.h"
#include "mitten_config.h"
#include "dispatcher.h"
#include "envelopes.h"
#include "framing.h"
#include "recognition.h"
#include "state_machine.h"
#include "validation.h"

using namespace mitten;

namespace {

class FakeSensors : public ISensorProvider {
 public:
  SensorSample nextSample;
  FakeSensors() {
    const double init[7] = {1875, 0, 2180, 0, 0, 0.5, 29.5};
    std::memcpy(nextSample.values, init, sizeof(init));
  }
  bool calibrate(std::string&) override { return true; }
  bool captureSample(SensorSample& out, std::string&) override {
    out = nextSample;
    return true;
  }
};

class MemProfileStorage : public IProfileStorage {
 public:
  bool hasProfile = false;
  ProfileMeta savedMeta{};
  std::vector<GestureSlot> savedSlots;
  std::vector<std::string> stagingLines;
  bool stagingOpen = false;

  bool loadProfile(ProfileMeta& metaOut, std::vector<GestureSlot>& slotsOut) override {
    if (!hasProfile) return false;
    metaOut = savedMeta;
    slotsOut = savedSlots;
    return true;
  }
  bool stagingExists() override { return stagingOpen; }
  bool beginStaging(const std::string& headerJsonLine) override {
    stagingLines.clear();
    stagingLines.push_back(headerJsonLine);
    stagingOpen = true;
    return true;
  }
  bool appendStagingLine(const std::string& gestureJsonLine) override {
    if (!stagingOpen) return false;
    stagingLines.push_back(gestureJsonLine);
    return true;
  }
  void removeStaging() override {
    stagingOpen = false;
    stagingLines.clear();
  }
  bool promoteStagingToProfile(const ProfileMeta& meta, std::vector<GestureSlot>& slotsOut) override {
    if (!stagingOpen || stagingLines.size() != static_cast<size_t>(meta.gestureCount + 1)) return false;
    std::vector<GestureSlot> next;
    for (size_t i = 1; i < stagingLines.size(); ++i) {
      JsonDocument d;
      if (deserializeJson(d, stagingLines[i]) != DeserializationError::Ok) return false;
      std::vector<std::string> errs;
      GestureSlot slot{};
      if (!validateGesture(d.as<JsonObjectConst>(), errs, &slot)) return false;
      next.push_back(slot);
    }
    savedMeta = meta;
    savedSlots = next;
    hasProfile = true;
    slotsOut = next;
    removeStaging();
    return true;
  }
};

class MemReader : public IAudioFileReader {
 public:
  explicit MemReader(const std::vector<uint8_t>& buf) : buf_(buf) {}
  uint32_t size() const override { return static_cast<uint32_t>(buf_.size()); }
  uint32_t tell() const override { return pos_; }
  bool seek(uint32_t pos) override {
    if (pos > buf_.size()) return false;
    pos_ = pos;
    return true;
  }
  size_t read(uint8_t* dst, size_t len) override {
    if (pos_ >= buf_.size()) return 0;
    size_t avail = buf_.size() - pos_;
    size_t n = len < avail ? len : avail;
    std::memcpy(dst, buf_.data() + pos_, n);
    pos_ += static_cast<uint32_t>(n);
    return n;
  }

 private:
  const std::vector<uint8_t>& buf_;
  uint32_t pos_ = 0;
};

class MemAudioFS : public IAudioFS {
 public:
  std::map<std::string, std::vector<uint8_t>> files;
  bool mounted = true;
  uint64_t freeSpace = 10ULL * 1024ULL * 1024ULL;

  bool isMounted() const override { return mounted; }
  bool ensureAudioDirs() override { return mounted; }
  uint64_t freeBytes() override { return freeSpace; }
  bool fileExists(const char* path) override { return files.count(path) > 0; }
  bool fileSize(const char* path, uint32_t& outSize) override {
    auto it = files.find(path);
    if (it == files.end()) return false;
    outSize = static_cast<uint32_t>(it->second.size());
    return true;
  }
  bool listStagingFiles(std::vector<std::string>& outNames) override {
    outNames.clear();
    const std::string prefix = "/staging/";
    for (const auto& kv : files) {
      if (kv.first.rfind(prefix, 0) == 0) {
        outNames.push_back(kv.first.substr(prefix.size()));
      }
    }
    return true;
  }
  bool removeFile(const char* path) override {
    files.erase(path);
    return true;
  }
  bool renameFile(const char* from, const char* to) override {
    auto it = files.find(from);
    if (it == files.end()) return false;
    files[to] = std::move(it->second);
    files.erase(it);
    return true;
  }
  bool createEmpty(const char* path) override {
    files[path] = {};
    return true;
  }
  bool appendBytes(const char* path, const uint8_t* data, size_t len) override {
    auto it = files.find(path);
    if (it == files.end()) return false;
    it->second.insert(it->second.end(), data, data + len);
    return true;
  }
  IAudioFileReader* openRead(const char* path) override {
    auto it = files.find(path);
    if (it == files.end()) return nullptr;
    return new MemReader(it->second);
  }
  void closeRead(IAudioFileReader* reader) override { delete reader; }
};

class FakeAudioPlayer : public IAudioPlayer {
 public:
  bool playing = false;
  int lastTrack = 0;
  bool isPlaying() const override { return playing; }
  bool requestTrack(int track) override {
    lastTrack = track;
    return true;
  }
};

std::string encodeB64(const uint8_t* data, size_t len) {
  static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  for (size_t i = 0; i < len; i += 3) {
    uint32_t b = static_cast<uint32_t>(data[i]) << 16;
    if (i + 1 < len) b |= static_cast<uint32_t>(data[i + 1]) << 8;
    if (i + 2 < len) b |= static_cast<uint32_t>(data[i + 2]);
    out.push_back(T[(b >> 18) & 63]);
    out.push_back(T[(b >> 12) & 63]);
    out.push_back(i + 1 < len ? T[(b >> 6) & 63] : '=');
    out.push_back(i + 2 < len ? T[b & 63] : '=');
  }
  return out;
}

std::vector<uint8_t> makePcm16MonoWav(size_t numSamples) {
  uint32_t dataBytes = static_cast<uint32_t>(numSamples * 2);
  uint32_t riffSize = 36 + dataBytes;
  std::vector<uint8_t> wav(44 + dataBytes, 0);
  std::memcpy(&wav[0], "RIFF", 4);
  wav[4] = riffSize & 0xFF;
  wav[5] = (riffSize >> 8) & 0xFF;
  wav[6] = (riffSize >> 16) & 0xFF;
  wav[7] = (riffSize >> 24) & 0xFF;
  std::memcpy(&wav[8], "WAVEfmt ", 8);
  wav[16] = 16; // fmt chunk size
  wav[20] = 1;  // PCM
  wav[22] = 1;  // mono
  // 16000 Hz = 0x3E80
  wav[24] = 0x80;
  wav[25] = 0x3E;
  // byteRate = 32000 = 0x7D00
  wav[28] = 0x00;
  wav[29] = 0x7D;
  wav[32] = 2;  // blockAlign
  wav[34] = 16; // bitsPerSample
  std::memcpy(&wav[36], "data", 4);
  wav[40] = dataBytes & 0xFF;
  wav[41] = (dataBytes >> 8) & 0xFF;
  wav[42] = (dataBytes >> 16) & 0xFF;
  wav[43] = (dataBytes >> 24) & 0xFF;
  for (size_t i = 0; i < numSamples; ++i) {
    int16_t s = static_cast<int16_t>((i % 32) * 500);
    wav[44 + i * 2] = static_cast<uint8_t>(s & 0xFF);
    wav[44 + i * 2 + 1] = static_cast<uint8_t>((s >> 8) & 0xFF);
  }
  return wav;
}

std::string makeGestureJson(int id, int track, int baseFlex) {
  JsonDocument g;
  g["id"] = id;
  char nm[32];
  std::snprintf(nm, sizeof(nm), "Gesto_%d", id);
  g["name"] = nm;
  g["audioTrack"] = track;
  JsonObject d = g["data"].to<JsonObject>();
  d["version"] = 1;
  d["dimensions"] = 7;
  JsonArray order = d["dimensionOrder"].to<JsonArray>();
  order.add("flex1");
  order.add("flex2");
  order.add("flex3");
  order.add("flex4");
  order.add("flex5");
  order.add("mpuX");
  order.add("mpuY");
  JsonArray samples = d["samples"].to<JsonArray>();
  for (int i = 0; i < 3; ++i) {
    JsonArray row = samples.add<JsonArray>();
    row.add(baseFlex);
    row.add(0);
    row.add(baseFlex);
    row.add(0);
    row.add(0);
    row.add(0.0);
    row.add(static_cast<double>((id % 10) * 10 - 40));
  }
  JsonObject sum = d["summary"].to<JsonObject>();
  const char* sk[3] = {"min", "max", "mean"};
  for (int k = 0; k < 3; ++k) {
    JsonArray arr = sum[sk[k]].to<JsonArray>();
    arr.add(baseFlex);
    arr.add(0);
    arr.add(baseFlex);
    arr.add(0);
    arr.add(0);
    arr.add(0.0);
    arr.add(static_cast<double>((id % 10) * 10 - 40));
  }
  d["sampleCount"] = 3;
  d["captureDurationMs"] = 60;
  d["samplingPeriodMs"] = 20;
  JsonObject u = d["units"].to<JsonObject>();
  u["flex"] = "adc12";
  u["mpu"] = "degrees";
  std::string out;
  serializeJson(g, out);
  return out;
}

void doHandshake(FirmwareDispatcher& disp, std::vector<std::string>& out) {
  std::string hs = "{\"v\":2,\"type\":\"request\",\"id\":\"hs-1\",\"command\":\"device.handshake\","
                   "\"payload\":{\"client\":\"MITTEN_WEB\",\"supportedProtocolVersions\":[1,2]}}\n";
  disp.feedBytes(100, reinterpret_cast<const uint8_t*>(hs.data()), hs.size());
  TEST_ASSERT_EQUAL_UINT32(1, out.size());
  JsonDocument resp;
  TEST_ASSERT_TRUE(deserializeJson(resp, out[0]) == DeserializationError::Ok);
  TEST_ASSERT_TRUE(resp["ok"].as<bool>());
  TEST_ASSERT_EQUAL_STRING("MITTEN", resp["result"]["device"].as<const char*>());
  TEST_ASSERT_EQUAL_INT(50, resp["result"]["capabilities"]["maxGestures"].as<int>());
  TEST_ASSERT_EQUAL_INT(8192, resp["result"]["capabilities"]["maxMessageBytes"].as<int>());
  out.clear();
}

} // namespace

void test_ndjson_framing_and_errors() {
  NdjsonParser parser(64);
  std::vector<ParseItem> items;
  const char* part1 = "   \n{\"v\":2,";
  parser.push(reinterpret_cast<const uint8_t*>(part1), std::strlen(part1), items);
  TEST_ASSERT_EQUAL_UINT32(0, items.size());
  TEST_ASSERT_TRUE(parser.hasPending());

  const char* part2 = "\"a\":1}\r\n{\"bad\":\n";
  parser.push(reinterpret_cast<const uint8_t*>(part2), std::strlen(part2), items);
  TEST_ASSERT_EQUAL_UINT32(2, items.size());
  TEST_ASSERT_FALSE(items[0].isError);
  TEST_ASSERT_TRUE(items[1].isError);
  TEST_ASSERT_EQUAL_STRING("INVALID_JSON", items[1].error.type.c_str());

  items.clear();
  std::string big(80, 'x');
  big += "\n{\"ok\":1}\n";
  parser.push(reinterpret_cast<const uint8_t*>(big.data()), big.size(), items);
  TEST_ASSERT_EQUAL_UINT32(2, items.size());
  TEST_ASSERT_TRUE(items[0].isError);
  TEST_ASSERT_EQUAL_STRING("MESSAGE_TOO_LARGE", items[0].error.type.c_str());
  TEST_ASSERT_FALSE(items[1].isError);
}

void test_handshake_gate_and_status() {
  FakeSensors sensors;
  MemProfileStorage storage;
  MemAudioFS fs;
  FakeAudioPlayer player;
  std::vector<std::string> emitted;
  FirmwareDispatcher disp([&](const std::string& s) { emitted.push_back(s); },
                          &sensors, &storage, &fs, &player);
  disp.startup(0);
  emitted.clear();

  std::string stReq = "{\"v\":2,\"type\":\"request\",\"id\":\"st-0\",\"command\":\"device.status\",\"payload\":{}}\n";
  disp.feedBytes(10, reinterpret_cast<const uint8_t*>(stReq.data()), stReq.size());
  TEST_ASSERT_EQUAL_UINT32(1, emitted.size());
  JsonDocument errDoc;
  deserializeJson(errDoc, emitted[0]);
  TEST_ASSERT_FALSE(errDoc["ok"].as<bool>());
  TEST_ASSERT_EQUAL_STRING("HANDSHAKE_REQUIRED", errDoc["error"]["code"].as<const char*>());
  emitted.clear();

  doHandshake(disp, emitted);

  std::string stReq2 = "{\"v\":2,\"type\":\"request\",\"id\":\"st-1\",\"command\":\"device.status\",\"payload\":{}}\n";
  disp.feedBytes(200, reinterpret_cast<const uint8_t*>(stReq2.data()), stReq2.size());
  TEST_ASSERT_EQUAL_UINT32(1, emitted.size());
  JsonDocument okDoc;
  deserializeJson(okDoc, emitted[0]);
  TEST_ASSERT_TRUE(okDoc["ok"].as<bool>());
  TEST_ASSERT_EQUAL_STRING("IDLE", okDoc["result"]["state"].as<const char*>());
}

void test_recognition_50_gestures_and_ties() {
  GestureRecognizer rec;
  std::vector<GestureSlot> profile;
  for (int i = 1; i <= 50; ++i) {
    GestureSlot g{};
    g.id = 100 + i;
    g.audioTrack = i;
    int flex = 800 + (i - 1) * 50;
    for (int d = 0; d < 5; ++d) {
      g.summary.min[d] = (d == 0) ? flex : 0;
      g.summary.max[d] = (d == 0) ? flex : 0;
    }
    g.summary.min[5] = g.summary.max[5] = 0;
    g.summary.min[6] = g.summary.max[6] = (i % 5) * 10.0;
    profile.push_back(g);
  }
  rec.loadProfile(profile);

  SensorSample sample{};
  sample.values[0] = 800 + 49 * 50.0;
  sample.values[6] = (50 % 5) * 10.0;
  RecognitionResult res = rec.recognize(sample);
  TEST_ASSERT_TRUE(res.matched);
  TEST_ASSERT_EQUAL_INT32(150, res.gestureId);
  TEST_ASSERT_EQUAL_INT(50, res.audioTrack);

  SensorSample farSample{};
  for (int i = 0; i < 5; ++i) farSample.values[i] = 4095;
  farSample.values[5] = 170;
  farSample.values[6] = -170;
  TEST_ASSERT_FALSE(rec.recognize(farSample).matched);
}

void test_capture_lifecycle() {
  FakeSensors sensors;
  MemProfileStorage storage;
  MemAudioFS fs;
  FakeAudioPlayer player;
  std::vector<std::string> emitted;
  FirmwareDispatcher disp([&](const std::string& s) { emitted.push_back(s); },
                          &sensors, &storage, &fs, &player);
  disp.startup(0);
  emitted.clear();
  doHandshake(disp, emitted);

  std::string req = "{\"v\":2,\"type\":\"request\",\"id\":\"cap-1\",\"command\":\"capture.start\",\"payload\":{}}\n";
  disp.feedBytes(1000, reinterpret_cast<const uint8_t*>(req.data()), req.size());
  TEST_ASSERT_EQUAL(FirmwareState::CAPTURING, disp.state());
  TEST_ASSERT_TRUE(emitted.size() >= 2);
  emitted.clear();

  // PREPARING -> RECORDING at 2000ms, then 50 samples every 20ms
  disp.update(2005);
  uint32_t t = 2005;
  for (int i = 0; i < 55; ++i) {
    t += 20;
    disp.update(t);
    if (disp.state() == FirmwareState::IDLE) break;
  }
  TEST_ASSERT_EQUAL(FirmwareState::IDLE, disp.state());

  bool sawCompleted = false;
  for (const auto& evStr : emitted) {
    JsonDocument doc;
    deserializeJson(doc, evStr);
    if (std::strcmp(doc["event"] | "", "capture.completed") == 0) {
      sawCompleted = true;
      std::vector<std::string> errs;
      TEST_ASSERT_TRUE(validateGestureData(doc["data"]["data"].as<JsonObjectConst>(), errs));
      TEST_ASSERT_EQUAL_INT(50, doc["data"]["data"]["sampleCount"].as<int>());
      TEST_ASSERT_TRUE(evStr.size() <= BOOTSTRAP_MAX_MESSAGE_BYTES);
    }
  }
  TEST_ASSERT_TRUE(sawCompleted);
}

void test_sync_50_gestures_commit_and_timeout() {
  FakeSensors sensors;
  MemProfileStorage storage;
  MemAudioFS fs;
  FakeAudioPlayer player;
  std::vector<std::string> emitted;
  FirmwareDispatcher disp([&](const std::string& s) { emitted.push_back(s); },
                          &sensors, &storage, &fs, &player);
  disp.startup(0);
  emitted.clear();
  doHandshake(disp, emitted);

  std::string beginReq =
      "{\"v\":2,\"type\":\"request\",\"id\":\"sb-1\",\"command\":\"sync.begin\","
      "\"payload\":{\"syncId\":\"sync-50\",\"profileId\":\"prof-50\",\"profileRevision\":\"rev-1\",\"gestureCount\":50}}\n";
  disp.feedBytes(100, reinterpret_cast<const uint8_t*>(beginReq.data()), beginReq.size());
  TEST_ASSERT_EQUAL(FirmwareState::SYNCING, disp.state());
  emitted.clear();

  for (int i = 0; i < 50; ++i) {
    std::string gJson = makeGestureJson(1000 + i, i + 1, 500 + i * 60);
    std::string frame = "{\"v\":2,\"type\":\"request\",\"id\":\"sg-" + std::to_string(i) +
                        "\",\"command\":\"sync.gesture\",\"payload\":{\"syncId\":\"sync-50\",\"index\":" +
                        std::to_string(i) + ",\"gesture\":" + gJson + "}}\n";
    disp.feedBytes(200 + i * 10, reinterpret_cast<const uint8_t*>(frame.data()), frame.size());
    TEST_ASSERT_EQUAL_UINT32(1, emitted.size());
    JsonDocument r;
    deserializeJson(r, emitted[0]);
    TEST_ASSERT_TRUE(r["ok"].as<bool>());
    emitted.clear();
  }

  std::string commitReq =
      "{\"v\":2,\"type\":\"request\",\"id\":\"sc-1\",\"command\":\"sync.commit\",\"payload\":{\"syncId\":\"sync-50\"}}\n";
  disp.feedBytes(2000, reinterpret_cast<const uint8_t*>(commitReq.data()), commitReq.size());
  TEST_ASSERT_EQUAL(FirmwareState::IDLE, disp.state());
  TEST_ASSERT_EQUAL_UINT32(50, disp.loadedGestureCount());

  JsonDocument cResp;
  deserializeJson(cResp, emitted[0]);
  TEST_ASSERT_TRUE(cResp["ok"].as<bool>());
  TEST_ASSERT_EQUAL_INT(50, cResp["result"]["activeProfile"]["gestureCount"].as<int>());
  emitted.clear();

  // Verify timeout on abandoned sync
  std::string begin2 =
      "{\"v\":2,\"type\":\"request\",\"id\":\"sb-2\",\"command\":\"sync.begin\","
      "\"payload\":{\"syncId\":\"sync-to\",\"profileId\":\"prof-50\",\"profileRevision\":\"rev-2\",\"gestureCount\":1}}\n";
  disp.feedBytes(3000, reinterpret_cast<const uint8_t*>(begin2.data()), begin2.size());
  TEST_ASSERT_EQUAL(FirmwareState::SYNCING, disp.state());
  emitted.clear();
  disp.update(13001);
  TEST_ASSERT_EQUAL(FirmwareState::IDLE, disp.state());
  TEST_ASSERT_TRUE(emitted.size() >= 1);
}

void test_audio_upload_3072_chunks_and_status() {
  FakeSensors sensors;
  MemProfileStorage storage;
  MemAudioFS fs;
  FakeAudioPlayer player;
  std::vector<std::string> emitted;
  FirmwareDispatcher disp([&](const std::string& s) { emitted.push_back(s); },
                          &sensors, &storage, &fs, &player);
  disp.startup(0);
  emitted.clear();
  doHandshake(disp, emitted);

  std::vector<uint8_t> wav = makePcm16MonoWav(2000); // 4044 bytes total
  uint32_t crc = crc32Update(0, wav.data(), wav.size());

  std::string ab = "{\"v\":2,\"type\":\"request\",\"id\":\"ab-1\",\"command\":\"audio.begin\","
                   "\"payload\":{\"audioTrack\":2,\"sizeBytes\":" +
                   std::to_string(wav.size()) + ",\"crc32\":" + std::to_string(crc) + "}}\n";
  disp.feedBytes(100, reinterpret_cast<const uint8_t*>(ab.data()), ab.size());
  TEST_ASSERT_EQUAL(FirmwareState::SYNCING, disp.state());
  JsonDocument abResp;
  deserializeJson(abResp, emitted[0]);
  TEST_ASSERT_TRUE(abResp["ok"].as<bool>());
  TEST_ASSERT_EQUAL_INT(3072, abResp["result"]["chunkMaxBytes"].as<int>());
  emitted.clear();

  // Chunk 1: 3072 bytes
  std::string b64_1 = encodeB64(wav.data(), 3072);
  std::string ac1 = "{\"v\":2,\"type\":\"request\",\"id\":\"ac-1\",\"command\":\"audio.chunk\","
                    "\"payload\":{\"audioTrack\":2,\"offset\":0,\"data\":\"" +
                    b64_1 + "\"}}\n";
  disp.feedBytes(150, reinterpret_cast<const uint8_t*>(ac1.data()), ac1.size());
  JsonDocument ac1Resp;
  deserializeJson(ac1Resp, emitted[0]);
  TEST_ASSERT_TRUE(ac1Resp["ok"].as<bool>());
  TEST_ASSERT_EQUAL_INT(3072, ac1Resp["result"]["offset"].as<int>());
  emitted.clear();

  // Chunk 2: remaining 972 bytes
  std::string b64_2 = encodeB64(wav.data() + 3072, wav.size() - 3072);
  std::string ac2 = "{\"v\":2,\"type\":\"request\",\"id\":\"ac-2\",\"command\":\"audio.chunk\","
                    "\"payload\":{\"audioTrack\":2,\"offset\":3072,\"data\":\"" +
                    b64_2 + "\"}}\n";
  disp.feedBytes(200, reinterpret_cast<const uint8_t*>(ac2.data()), ac2.size());
  JsonDocument ac2Resp;
  deserializeJson(ac2Resp, emitted[0]);
  TEST_ASSERT_TRUE(ac2Resp["ok"].as<bool>());
  TEST_ASSERT_EQUAL_UINT32(wav.size(), ac2Resp["result"]["offset"].as<uint32_t>());
  emitted.clear();

  // Commit
  std::string cmt = "{\"v\":2,\"type\":\"request\",\"id\":\"cmt-1\",\"command\":\"audio.commit\","
                    "\"payload\":{\"audioTrack\":2}}\n";
  disp.feedBytes(250, reinterpret_cast<const uint8_t*>(cmt.data()), cmt.size());
  TEST_ASSERT_EQUAL(FirmwareState::IDLE, disp.state());
  JsonDocument cmtResp;
  deserializeJson(cmtResp, emitted[0]);
  TEST_ASSERT_TRUE(cmtResp["ok"].as<bool>());
  TEST_ASSERT_EQUAL_UINT32(wav.size(), cmtResp["result"]["sizeBytes"].as<uint32_t>());
  emitted.clear();

  // Status
  std::string st = "{\"v\":2,\"type\":\"request\",\"id\":\"as-1\",\"command\":\"audio.status\","
                   "\"payload\":{\"audioTrack\":2}}\n";
  disp.feedBytes(300, reinterpret_cast<const uint8_t*>(st.data()), st.size());
  JsonDocument stResp;
  deserializeJson(stResp, emitted[0]);
  TEST_ASSERT_TRUE(stResp["ok"].as<bool>());
  TEST_ASSERT_EQUAL_UINT32(1, stResp["result"]["tracks"].as<JsonArrayConst>().size());
  TEST_ASSERT_EQUAL_UINT32(crc, stResp["result"]["tracks"][0]["crc32"].as<uint32_t>());
}

void test_sync_commit_removes_stale_audio_tracks() {
  FakeSensors sensors;
  MemProfileStorage storage;
  MemAudioFS fs;
  FakeAudioPlayer player;
  std::vector<std::string> emitted;
  FirmwareDispatcher disp([&](const std::string& s) { emitted.push_back(s); },
                          &sensors, &storage, &fs, &player);
  disp.startup(0);
  emitted.clear();
  doHandshake(disp, emitted);

  // Sync gesture id=21 on track 1, then populate /audio/0001.wav
  std::string sb1 = "{\"v\":2,\"type\":\"request\",\"id\":\"sb1\",\"command\":\"sync.begin\","
                    "\"payload\":{\"syncId\":\"s1\",\"profileId\":\"p1\",\"profileRevision\":\"r1\",\"gestureCount\":1}}\n";
  disp.feedBytes(10, reinterpret_cast<const uint8_t*>(sb1.data()), sb1.size());
  std::string sg1 = "{\"v\":2,\"type\":\"request\",\"id\":\"sg1\",\"command\":\"sync.gesture\","
                    "\"payload\":{\"syncId\":\"s1\",\"index\":0,\"gesture\":" + makeGestureJson(21, 1, 1000) + "}}\n";
  disp.feedBytes(20, reinterpret_cast<const uint8_t*>(sg1.data()), sg1.size());
  std::string sc1 = "{\"v\":2,\"type\":\"request\",\"id\":\"sc1\",\"command\":\"sync.commit\",\"payload\":{\"syncId\":\"s1\"}}\n";
  disp.feedBytes(30, reinterpret_cast<const uint8_t*>(sc1.data()), sc1.size());
  emitted.clear();

  fs.files["/audio/0001.wav"] = makePcm16MonoWav(100);
  fs.files["/audio/0002.wav"] = makePcm16MonoWav(100);
  TEST_ASSERT_TRUE(fs.fileExists("/audio/0001.wav"));

  // Sync keeping track 2 unused / replacing id=21 with id=23 on track 1
  std::string sb2 = "{\"v\":2,\"type\":\"request\",\"id\":\"sb2\",\"command\":\"sync.begin\","
                    "\"payload\":{\"syncId\":\"s2\",\"profileId\":\"p1\",\"profileRevision\":\"r2\",\"gestureCount\":1}}\n";
  disp.feedBytes(40, reinterpret_cast<const uint8_t*>(sb2.data()), sb2.size());
  std::string sg2 = "{\"v\":2,\"type\":\"request\",\"id\":\"sg2\",\"command\":\"sync.gesture\","
                    "\"payload\":{\"syncId\":\"s2\",\"index\":0,\"gesture\":" + makeGestureJson(23, 1, 1200) + "}}\n";
  disp.feedBytes(50, reinterpret_cast<const uint8_t*>(sg2.data()), sg2.size());
  std::string sc2 = "{\"v\":2,\"type\":\"request\",\"id\":\"sc2\",\"command\":\"sync.commit\",\"payload\":{\"syncId\":\"s2\"}}\n";
  disp.feedBytes(60, reinterpret_cast<const uint8_t*>(sc2.data()), sc2.size());

  TEST_ASSERT_FALSE(fs.fileExists("/audio/0001.wav"));
  TEST_ASSERT_TRUE(fs.fileExists("/audio/0002.wav"));
}

void test_recognition_dead_flex_and_mpu_wrap() {
  GestureRecognizer rec;
  GestureSlot g1{};
  g1.id = 1;
  g1.audioTrack = 1;
  // Working flex1 (1400..1600) + weak flex2 (200..350); dead flex3..5 stuck at rail (0 or 4095)
  g1.summary.min[0] = 1400; g1.summary.max[0] = 1600; g1.summary.mean[0] = 1500;
  g1.summary.min[1] = 200;  g1.summary.max[1] = 350;  g1.summary.mean[1] = 275;
  g1.summary.min[2] = 4095; g1.summary.max[2] = 4095; g1.summary.mean[2] = 4095;
  g1.summary.min[3] = 0;    g1.summary.max[3] = 0;    g1.summary.mean[3] = 0;
  g1.summary.min[4] = 0;    g1.summary.max[4] = 0;    g1.summary.mean[4] = 0;
  g1.summary.min[5] = 175;  g1.summary.max[5] = 179;  g1.summary.mean[5] = 177;
  g1.summary.min[6] = -10;  g1.summary.max[6] = 10;   g1.summary.mean[6] = 0;

  rec.loadProfile({g1});
  TEST_ASSERT_TRUE(rec.channelWeight(0) > 0.9);
  TEST_ASSERT_TRUE(rec.channelWeight(1) > 0.9);
  TEST_ASSERT_TRUE(rec.channelWeight(2) < 0.5);
  TEST_ASSERT_TRUE(rec.channelWeight(3) < 0.5);
  TEST_ASSERT_TRUE(rec.channelWeight(4) < 0.5);

  // Sample wrapping across +/-180 deg (-178 is only 5 deg away from 177) with minor spike on dead flex4
  SensorSample nearWrap{};
  nearWrap.values[0] = 1520;
  nearWrap.values[1] = 290;
  nearWrap.values[2] = 4095;
  nearWrap.values[3] = 200; // noise on dead channel
  nearWrap.values[4] = 0;
  nearWrap.values[5] = -178.0;
  nearWrap.values[6] = 2.0;
  RecognitionResult ok = rec.recognize(nearWrap);
  TEST_ASSERT_TRUE(ok.matched);
  TEST_ASSERT_EQUAL_INT32(1, ok.gestureId);

  // Sample where active flex1 is way off (0 instead of 1500) must be rejected even if other channels match
  SensorSample badActive = nearWrap;
  badActive.values[0] = 0;
  TEST_ASSERT_FALSE(rec.recognize(badActive).matched);

  // Per-channel adaptive floor: weak thumb (0..600) vs strong middle/pinky (0..3087)
  GestureSlot gThumb{};
  gThumb.id = 10; gThumb.audioTrack = 1;
  gThumb.summary.min[0] = 750; gThumb.summary.max[0] = 790; gThumb.summary.mean[0] = 770; // pinky rest
  gThumb.summary.min[2] = 0;   gThumb.summary.max[2] = 0;   gThumb.summary.mean[2] = 0;   // middle rest
  gThumb.summary.min[4] = 520; gThumb.summary.max[4] = 590; gThumb.summary.mean[4] = 555; // thumb bent
  gThumb.summary.min[5] = -18; gThumb.summary.max[5] = -14; gThumb.summary.mean[5] = -16;
  gThumb.summary.min[6] = -16; gThumb.summary.max[6] = -12; gThumb.summary.mean[6] = -14;

  GestureSlot gMiddle{};
  gMiddle.id = 11; gMiddle.audioTrack = 2;
  gMiddle.summary.min[0] = 750;  gMiddle.summary.max[0] = 790;  gMiddle.summary.mean[0] = 770;
  gMiddle.summary.min[2] = 2600; gMiddle.summary.max[2] = 3000; gMiddle.summary.mean[2] = 2800; // middle bent
  gMiddle.summary.min[4] = 0;    gMiddle.summary.max[4] = 0;    gMiddle.summary.mean[4] = 0;    // thumb rest
  gMiddle.summary.min[5] = -18;  gMiddle.summary.max[5] = -14;  gMiddle.summary.mean[5] = -16;
  gMiddle.summary.min[6] = -16;  gMiddle.summary.max[6] = -12;  gMiddle.summary.mean[6] = -14;

  rec.loadProfile({gThumb, gMiddle});
  TEST_ASSERT_TRUE(rec.channelFloor(4) <= 170.0); // tight floor for 0..600 thumb
  TEST_ASSERT_TRUE(rec.channelFloor(2) >= 500.0); // wider floor for 0..3000 middle

  // Middle bent slightly less (2350 vs 2800) AND hand rotated wildly on MPU still matches gMiddle (MPU ignored)
  SensorSample midRelaxed{};
  midRelaxed.values[0] = 770; midRelaxed.values[2] = 2350; midRelaxed.values[4] = 0;
  midRelaxed.values[5] = 110.0; midRelaxed.values[6] = -85.0;
  TEST_ASSERT_TRUE(rec.channelWeight(5) == 0.0);
  TEST_ASSERT_TRUE(rec.channelWeight(6) == 0.0);
  RecognitionResult rMid = rec.recognize(midRelaxed);
  TEST_ASSERT_TRUE(rMid.matched);
  TEST_ASSERT_EQUAL_INT32(11, rMid.gestureId);

  // All fingers relaxed (thumb=0, middle=0) must NOT falsely trigger gThumb or gMiddle
  SensorSample allRest{};
  allRest.values[0] = 770; allRest.values[2] = 0; allRest.values[4] = 0;
  allRest.values[5] = -16; allRest.values[6] = -14;
  TEST_ASSERT_FALSE(rec.recognize(allRest).matched);

  // Even a low-range thumb gesture (center=250) must NEVER fire on all-zero rest
  GestureSlot gLowThumb{};
  gLowThumb.id = 12; gLowThumb.audioTrack = 3;
  gLowThumb.summary.min[4] = 220; gLowThumb.summary.max[4] = 280; gLowThumb.summary.mean[4] = 250;
  rec.loadProfile({gLowThumb});
  SensorSample zeroRest{};
  TEST_ASSERT_FALSE(rec.recognize(zeroRest).matched);
  SensorSample bentLowThumb{};
  bentLowThumb.values[4] = 290;
  TEST_ASSERT_TRUE(rec.recognize(bentLowThumb).matched);
}

void test_dispatcher_debounce_hysteresis_and_cooldown() {
  FakeSensors sensors;
  MemProfileStorage storage;
  MemAudioFS fs;
  FakeAudioPlayer player;
  std::vector<std::string> emitted;
  FirmwareDispatcher disp([&](const std::string& s) { emitted.push_back(s); },
                          &sensors, &storage, &fs, &player);
  disp.startup(0);
  emitted.clear();
  doHandshake(disp, emitted);

  // Load 1 gesture matching FakeSensors default ({1875, 0, 2180, 0, 0, 0.5, 29.5})
  std::string sb = "{\"v\":2,\"type\":\"request\",\"id\":\"sb-d\",\"command\":\"sync.begin\","
                   "\"payload\":{\"syncId\":\"sd1\",\"profileId\":\"pd\",\"profileRevision\":\"rd1\",\"gestureCount\":1}}\n";
  disp.feedBytes(10, reinterpret_cast<const uint8_t*>(sb.data()), sb.size());
  std::string sg = "{\"v\":2,\"type\":\"request\",\"id\":\"sg-d\",\"command\":\"sync.gesture\","
                   "\"payload\":{\"syncId\":\"sd1\",\"index\":0,\"gesture\":" + makeGestureJson(7, 1, 2000) + "}}\n";
  disp.feedBytes(20, reinterpret_cast<const uint8_t*>(sg.data()), sg.size());
  std::string sc = "{\"v\":2,\"type\":\"request\",\"id\":\"sc-d\",\"command\":\"sync.commit\",\"payload\":{\"syncId\":\"sd1\"}}\n";
  disp.feedBytes(30, reinterpret_cast<const uint8_t*>(sc.data()), sc.size());
  emitted.clear();

  // Default on mitten-fake is manual mode: auto-recognition does not fire until enabled,
  // while explicit audio.play triggers playback and emits recognition.detected immediately.
  TEST_ASSERT_FALSE(disp.autoRecognitionEnabled());
  std::string ap = "{\"v\":2,\"type\":\"request\",\"id\":\"ap-1\",\"command\":\"audio.play\","
                   "\"payload\":{\"audioTrack\":1,\"gestureId\":7}}\n";
  disp.feedBytes(50, reinterpret_cast<const uint8_t*>(ap.data()), ap.size());
  TEST_ASSERT_EQUAL_INT(1, player.lastTrack);
  TEST_ASSERT_TRUE(emitted.size() >= 2); // response + recognition.detected event
  emitted.clear();
  player.lastTrack = 0;

  disp.setAutoRecognitionEnabled(true);

  // Configure matching sample vs non-matching sample
  SensorSample matchSample{};
  matchSample.values[0] = 2000; matchSample.values[2] = 2000; matchSample.values[6] = 30.0;
  SensorSample missSample{};
  missSample.values[0] = 0; missSample.values[2] = 0; missSample.values[6] = -90.0;

  // 2 matching ticks followed by 1 miss (transient glitch) must NOT trigger
  sensors.nextSample = matchSample;
  disp.update(1000);
  disp.update(1100);
  TEST_ASSERT_EQUAL_INT(0, player.lastTrack);
  TEST_ASSERT_EQUAL_UINT32(0, emitted.size());
  sensors.nextSample = missSample;
  disp.update(1200);

  // 3 consecutive steady matching ticks MUST trigger exactly once
  sensors.nextSample = matchSample;
  disp.update(1300);
  disp.update(1400);
  TEST_ASSERT_EQUAL_INT(0, player.lastTrack);
  disp.update(1500);
  TEST_ASSERT_EQUAL_INT(1, player.lastTrack);
  TEST_ASSERT_EQUAL_UINT32(1, emitted.size());
  emitted.clear();
  player.lastTrack = 0;

  // 1-2 brief misses (hysteresis) then match again must NOT double-trigger
  sensors.nextSample = missSample;
  disp.update(1600);
  disp.update(1700);
  sensors.nextSample = matchSample;
  disp.update(1800);
  disp.update(1900);
  disp.update(2000);
  TEST_ASSERT_EQUAL_INT(0, player.lastTrack);

  // 3 consecutive misses release the pose; then 3 steady matches trigger again
  sensors.nextSample = missSample;
  disp.update(2100);
  disp.update(2200);
  disp.update(2300);

  // Simulate audio finishing -> 600ms cooldown blocks early ticks
  player.playing = true;
  disp.update(2400);
  player.playing = false;
  disp.update(2500); // sets cooldown until 3100
  sensors.nextSample = matchSample;
  disp.update(2700);
  disp.update(2800);
  disp.update(2900);
  TEST_ASSERT_EQUAL_INT(0, player.lastTrack);

  // After cooldown (3100ms), 3 steady ticks fire again
  disp.update(3200);
  disp.update(3300);
  disp.update(3400);
  TEST_ASSERT_EQUAL_INT(1, player.lastTrack);
}

int runUnityTests() {
  UNITY_BEGIN();
  RUN_TEST(test_ndjson_framing_and_errors);
  RUN_TEST(test_handshake_gate_and_status);
  RUN_TEST(test_recognition_50_gestures_and_ties);
  RUN_TEST(test_capture_lifecycle);
  RUN_TEST(test_sync_50_gestures_commit_and_timeout);
  RUN_TEST(test_audio_upload_3072_chunks_and_status);
  RUN_TEST(test_sync_commit_removes_stale_audio_tracks);
  RUN_TEST(test_recognition_dead_flex_and_mpu_wrap);
  RUN_TEST(test_dispatcher_debounce_hysteresis_and_cooldown);
  return UNITY_END();
}

#ifdef ARDUINO
#include <Arduino.h>
void setup() {
  Serial.begin(115200);
  delay(1000);
  runUnityTests();
}
void loop() {}
#else
int main() { return runUnityTests(); }
#endif
