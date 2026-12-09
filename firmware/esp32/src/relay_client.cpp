#include "relay_client.h"
#include <ArduinoJson.h>
#include <cstdlib>
#include <cstring>

namespace mitten_esp32 {

static const uint32_t BACKOFF_MS[5] = {2000, 5000, 10000, 30000, 60000};
static const size_t INBOX_MAX = 32;
static const size_t OUTBOX_MAX = 64;
static const size_t MAX_WS_PAYLOAD = 16384;

RelayClient::RelayClient(LittleFsStorage* storage, WifiPortal* wifi, const std::string& url)
    : storage_(storage), wifi_(wifi) {
  parsedUrl_ = parseUrl(url);
}

RelayClient::ParsedUrl RelayClient::parseUrl(const std::string& url) {
  ParsedUrl res;
  std::string rest;
  if (url.rfind("wss://", 0) == 0) {
    res.secure = true;
    res.port = 443;
    rest = url.substr(6);
  } else if (url.rfind("ws://", 0) == 0) {
    res.secure = false;
    res.port = 80;
    rest = url.substr(5);
  } else {
    return res;
  }

  size_t slash = rest.find('/');
  std::string hostport = (slash == std::string::npos) ? rest : rest.substr(0, slash);
  res.path = (slash == std::string::npos) ? "/" : rest.substr(slash);

  size_t colon = hostport.rfind(':');
  if (colon != std::string::npos) {
    res.host = hostport.substr(0, colon);
    long p = std::strtol(hostport.substr(colon + 1).c_str(), nullptr, 10);
    if (p <= 0 || p > 65535) return res;
    res.port = static_cast<uint16_t>(p);
  } else {
    res.host = hostport;
  }
  res.valid = !res.host.empty();
  return res;
}

void RelayClient::begin() {
  if (storage_) {
    auth_ = storage_->loadRelay();
  }
  ws_.onEvent([this](WStype_t type, uint8_t* payload, size_t length) {
    handleWsEvent(type, payload, length);
  });
  ws_.enableHeartbeat(25000, 10000, 2);
  ws_.setReconnectInterval(500); // actual reconnect backoff is managed by RelayClient::update()
}

void RelayClient::setPairCode(const std::string& code) {
  if (code.size() != 6) return;
  auth_.pairCode = code;
  auth_.deviceToken.clear();
  if (storage_) storage_->saveRelay(auth_);
  lastError_.clear();
  if (wsStarted_) {
    ws_.disconnect();
    wsStarted_ = false;
  }
  wsConnected_ = false;
  state_ = RelayState::IDLE;
  retryAttempt_ = 0;
  nextAttemptMs_ = millis();
}

void RelayClient::startConnect(uint32_t nowMs) {
  outbox_.clear();
  rxFragActive_ = false;
  rxFragBuf_.clear();
  Serial.printf("[RELAY] Connecting %s://%s:%u%s\n",
                parsedUrl_.secure ? "wss" : "ws",
                parsedUrl_.host.c_str(),
                (unsigned)parsedUrl_.port,
                parsedUrl_.path.c_str());
  if (parsedUrl_.secure) {
    ws_.beginSSL(parsedUrl_.host.c_str(), parsedUrl_.port, parsedUrl_.path.c_str());
  } else {
    ws_.begin(parsedUrl_.host.c_str(), parsedUrl_.port, parsedUrl_.path.c_str());
  }
  wsStarted_ = true;
  wsConnected_ = false;
  state_ = RelayState::CONNECTING;
  connectStartedMs_ = nowMs;
}

void RelayClient::handleControlEvent(const std::string& msg) {
  JsonDocument doc;
  if (deserializeJson(doc, msg) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) return;
  const char* ev = doc["event"].as<const char*>();
  if (!ev) return;

  if (std::strcmp(ev, "error") == 0) {
    const char* code = doc["code"].as<const char*>();
    if (code && (std::strcmp(code, "UNAUTHORIZED") == 0 || std::strcmp(code, "REVOKED") == 0)) {
      lastError_ = !auth_.pairCode.empty() ? "Codigo de vinculacion invalido o vencido."
                                           : "El servidor rechazo el token; vincular de nuevo.";
      auth_ = RelayAuthData{};
      if (storage_) storage_->clearRelay();
      ws_.disconnect();
      wsStarted_ = false;
      wsConnected_ = false;
      state_ = RelayState::UNPAIRED;
    } else if (code && std::strcmp(code, "RATE_LIMITED") == 0) {
      lastError_ = "Demasiados intentos de vinculacion.";
      ws_.disconnect();
      wsStarted_ = false;
      wsConnected_ = false;
      state_ = RelayState::IDLE;
    }
    return;
  }

  if (state_ != RelayState::ONLINE) {
    if (std::strcmp(ev, "paired") == 0 && doc["deviceToken"].is<const char*>()) {
      auth_.deviceToken = doc["deviceToken"].as<const char*>();
      auth_.pairCode.clear();
      if (storage_) storage_->saveRelay(auth_);
      Serial.println("[RELAY] Paired and deviceToken stored");
    } else if (std::strcmp(ev, "ready") == 0) {
      state_ = RelayState::ONLINE;
      wasOnline_ = true;
      lastError_.clear();
      retryAttempt_ = 0;
      Serial.println("[RELAY] ONLINE (ready)");
    }
  }
}

void RelayClient::handleWsDisconnect(const uint8_t* payload, size_t length) {
  if (payload && length >= 2) {
    uint16_t code = (static_cast<uint16_t>(payload[0]) << 8) | payload[1];
    if (code == 4003) {
      lastError_ = !auth_.pairCode.empty() ? "Codigo de vinculacion invalido o vencido."
                                           : "Token rechazado por el servidor; vincular de nuevo.";
      auth_ = RelayAuthData{};
      if (storage_) storage_->clearRelay();
    } else if (code == 4029) {
      lastError_ = "Demasiados intentos de vinculacion.";
    }
  }
  wsStarted_ = false;
  wsConnected_ = false;
  rxFragActive_ = false;
  rxFragBuf_.clear();
  outbox_.clear();
  if (wasOnline_) {
    wasOnline_ = false;
    retryAttempt_ = 0;
  }
  state_ = RelayState::IDLE;
  uint32_t waitMs = BACKOFF_MS[retryAttempt_ < 5 ? retryAttempt_ : 4];
  nextAttemptMs_ = millis() + waitMs;
  if (retryAttempt_ < 4) retryAttempt_++;
}

void RelayClient::handleTextMessage(std::string&& text) {
  if (text.empty() || text.size() > MAX_WS_PAYLOAD) return;
  if (text.front() == '{' && text.find("\"relay\"") != std::string::npos) {
    JsonDocument check;
    if (deserializeJson(check, text) == DeserializationError::Ok &&
        check["type"].is<const char*>() &&
        std::strcmp(check["type"].as<const char*>(), "relay") == 0) {
      handleControlEvent(text);
      return;
    }
  }
  if (state_ == RelayState::ONLINE && inbox_.size() < INBOX_MAX) {
    if (text.back() != '\n') text.push_back('\n');
    inbox_.push_back(std::move(text));
  }
}

void RelayClient::handleWsEvent(WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED: {
      wsConnected_ = true;
      rxFragActive_ = false;
      rxFragBuf_.clear();
      Serial.println("[RELAY] WebSocket connected, authenticating...");
      JsonDocument doc;
      if (!auth_.pairCode.empty()) {
        doc["type"] = "pair";
        doc["code"] = auth_.pairCode;
      } else {
        doc["type"] = "auth";
        doc["deviceToken"] = auth_.deviceToken;
      }
      std::string out;
      serializeJson(doc, out);
      ws_.sendTXT(out.c_str(), out.size());
      break;
    }
    case WStype_DISCONNECTED:
      Serial.println("[RELAY] WebSocket disconnected");
      handleWsDisconnect(payload, length);
      break;
    case WStype_TEXT: {
      if (!payload || length == 0 || length > MAX_WS_PAYLOAD) return;
      std::string text(reinterpret_cast<const char*>(payload), length);
      handleTextMessage(std::move(text));
      break;
    }
    case WStype_FRAGMENT_TEXT_START: {
      rxFragBuf_.clear();
      if (!payload || length > MAX_WS_PAYLOAD) {
        rxFragActive_ = false;
        return;
      }
      rxFragActive_ = true;
      rxFragBuf_.assign(reinterpret_cast<const char*>(payload), length);
      break;
    }
    case WStype_FRAGMENT: {
      if (!rxFragActive_ || !payload) return;
      if (rxFragBuf_.size() + length > MAX_WS_PAYLOAD) {
        rxFragActive_ = false;
        rxFragBuf_.clear();
        return;
      }
      rxFragBuf_.append(reinterpret_cast<const char*>(payload), length);
      break;
    }
    case WStype_FRAGMENT_FIN: {
      if (!rxFragActive_) return;
      rxFragActive_ = false;
      if (payload && length > 0) {
        if (rxFragBuf_.size() + length > MAX_WS_PAYLOAD) {
          rxFragBuf_.clear();
          return;
        }
        rxFragBuf_.append(reinterpret_cast<const char*>(payload), length);
      }
      std::string full = std::move(rxFragBuf_);
      rxFragBuf_.clear();
      handleTextMessage(std::move(full));
      break;
    }
    case WStype_ERROR:
      lastError_ = "WebSocket error";
      break;
    default:
      break;
  }
}

bool RelayClient::popInbound(std::string& outNdjsonLine) {
  if (inbox_.empty()) return false;
  outNdjsonLine = std::move(inbox_.front());
  inbox_.pop_front();
  return true;
}

void RelayClient::enqueueOutbound(const std::string& ndjsonText) {
  if (state_ != RelayState::ONLINE || ndjsonText.empty()) return;
  size_t start = 0;
  while (start < ndjsonText.size()) {
    size_t nl = ndjsonText.find('\n', start);
    std::string line = (nl == std::string::npos)
                           ? ndjsonText.substr(start)
                           : ndjsonText.substr(start, nl - start);
    if (!line.empty()) {
      if (outbox_.size() >= OUTBOX_MAX) outbox_.pop_front();
      outbox_.push_back(std::move(line));
    }
    if (nl == std::string::npos) break;
    start = nl + 1;
  }
}

void RelayClient::update(uint32_t nowMs) {
  if (!parsedUrl_.valid) {
    lastError_ = "RELAY_URL sin configurar";
    state_ = RelayState::IDLE;
    return;
  }

  if (!wifi_ || !wifi_->isConnected()) {
    if (wsStarted_) {
      ws_.disconnect();
      wsStarted_ = false;
      wsConnected_ = false;
      outbox_.clear();
    }
    state_ = RelayState::IDLE;
    return;
  }

  if (auth_.pairCode.empty() && auth_.deviceToken.empty()) {
    if (wsStarted_) {
      ws_.disconnect();
      wsStarted_ = false;
      wsConnected_ = false;
    }
    state_ = RelayState::UNPAIRED;
    return;
  }

  if (!wsStarted_) {
    if (static_cast<int32_t>(nowMs - nextAttemptMs_) >= 0) {
      startConnect(nowMs);
    }
    return;
  }

  if (state_ == RelayState::CONNECTING && !wsConnected_ && (nowMs - connectStartedMs_ > 20000)) {
    ws_.disconnect();
    handleWsDisconnect(nullptr, 0);
    return;
  }

  ws_.loop();

  if (state_ == RelayState::ONLINE && !outbox_.empty()) {
    // Send up to 4 frames per tick to keep sensor/audio loop responsive
    for (int i = 0; i < 4 && !outbox_.empty(); ++i) {
      std::string& front = outbox_.front();
      ws_.sendTXT(front.c_str(), front.size());
      outbox_.pop_front();
    }
  }
}

} // namespace mitten_esp32
