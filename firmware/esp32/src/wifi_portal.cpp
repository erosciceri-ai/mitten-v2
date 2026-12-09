#include "wifi_portal.h"
#include "hardware_config.h"
#include <Arduino.h>
#include <WiFi.h>
#include <algorithm>
#include <cstdio>
#include <map>

namespace mitten_esp32 {

static const uint32_t RETRY_DELAYS_MS[3] = {5000, 15000, 60000};
static const uint32_t CONNECT_TIMEOUT_MS = 15000;

WifiPortal::WifiPortal(LittleFsStorage* storage, PairCodeCallback onPairCode)
    : storage_(storage), onPairCode_(std::move(onPairCode)) {}

void WifiPortal::begin() {
  pinMode(mitten_hw::PORTAL_BUTTON_PIN, INPUT_PULLUP);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);

  if (storage_) {
    creds_ = storage_->loadWifi();
  }
  if (!creds_.valid) {
    wantPortal_ = true;
  } else {
    startConnecting(millis());
  }
}

std::string WifiPortal::localIp() const {
  if (WiFi.status() == WL_CONNECTED) {
    return WiFi.localIP().toString().c_str();
  }
  return "";
}

void WifiPortal::pollButton(uint32_t nowMs) {
  bool pressed = (digitalRead(mitten_hw::PORTAL_BUTTON_PIN) == LOW);
  if (pressed) {
    if (!buttonPressed_) {
      buttonPressed_ = true;
      buttonDownSinceMs_ = nowMs;
    } else if (nowMs - buttonDownSinceMs_ >= mitten_hw::PORTAL_BUTTON_HOLD_MS) {
      buttonPressed_ = false;
      wantPortal_ = true;
    }
  } else {
    buttonPressed_ = false;
  }
}

void WifiPortal::startConnecting(uint32_t nowMs) {
  if (!creds_.valid) {
    state_ = WifiState::OFFLINE;
    return;
  }
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(creds_.ssid.c_str(), creds_.password.c_str());
  state_ = WifiState::CONNECTING;
  connectStartMs_ = nowMs;
}

void WifiPortal::startPortal(uint32_t nowMs) {
  state_ = WifiState::PROVISIONING;
  savedInPortal_ = false;
  portalStartMs_ = nowMs;

  scannedNetworks_.clear();
  WiFi.mode(WIFI_AP_STA);
  int n = WiFi.scanNetworks();
  if (n > 0) {
    std::map<std::string, int32_t> best;
    for (int i = 0; i < n; ++i) {
      String ss = WiFi.SSID(i);
      if (ss.isEmpty()) continue;
      std::string name(ss.c_str());
      int32_t rssi = WiFi.RSSI(i);
      if (!best.count(name) || rssi > best[name]) best[name] = rssi;
    }
    std::vector<std::pair<int32_t, std::string>> sorted;
    for (const auto& kv : best) sorted.push_back({-kv.second, kv.first});
    std::sort(sorted.begin(), sorted.end());
    for (const auto& p : sorted) scannedNetworks_.push_back(p.second);
  }
  WiFi.scanDelete();

  uint64_t mac = ESP.getEfuseMac();
  char apName[32];
  std::snprintf(apName, sizeof(apName), "%s%02X%02X",
                mitten_hw::AP_PREFIX,
                static_cast<unsigned>((mac >> 32) & 0xFF),
                static_cast<unsigned>((mac >> 40) & 0xFF));

  WiFi.softAP(apName, MITTEN_AP_PASSWORD, 1, 0, 2);
  Serial.printf("[WIFI] Portal AP active: %s (http://%s)\n", apName, WiFi.softAPIP().toString().c_str());

  server_.reset(new WebServer(80));
  server_->on("/", HTTP_GET, [this]() { handleRoot(); });
  server_->on("/save", HTTP_POST, [this]() { handleSave(); });
  server_->onNotFound([this]() { handleRoot(); });
  server_->begin();
}

void WifiPortal::stopPortal() {
  if (server_) {
    server_->stop();
    server_.reset();
  }
  WiFi.softAPdisconnect(true);
  WiFi.mode(creds_.valid ? WIFI_STA : WIFI_OFF);
}

std::string WifiPortal::escapeHtml(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '"') out += "&quot;";
    else out.push_back(c);
  }
  return out;
}

bool WifiPortal::isValidSsidPassword(const std::string& ssid, const std::string& pass, std::string& errOut) {
  if (ssid.empty() || ssid.size() > 32) {
    errOut = "El nombre de la red debe tener entre 1 y 32 bytes.";
    return false;
  }
  if (!pass.empty() && (pass.size() < 8 || pass.size() > 63)) {
    errOut = "La contrasena debe tener entre 8 y 63 caracteres (o vacia si es abierta).";
    return false;
  }
  return true;
}

std::string WifiPortal::buildPageHtml() const {
  std::string options;
  for (const auto& net : scannedNetworks_) {
    options += "<option value=\"" + escapeHtml(net) + "\">";
  }
  std::string errBlock;
  if (!lastError_.empty()) {
    errBlock = "<p style='color:#b00020'>" + escapeHtml(lastError_) + "</p>";
  }
  return std::string(
             "<!doctype html><meta charset=utf-8>"
             "<meta name=viewport content='width=device-width,initial-scale=1'>"
             "<title>MITTEN - Wi-Fi</title>"
             "<body style='font-family:sans-serif;max-width:420px;margin:2em auto;padding:0 1em'>"
             "<h2>MITTEN: configurar Wi-Fi</h2>") +
         errBlock +
         "<form method=post action=/save>"
         "<p><label>Red (solo 2,4 GHz)<br>"
         "<input name=ssid list=nets required maxlength=32 style='width:100%'></label>"
         "<datalist id=nets>" +
         options +
         "</datalist></p>"
         "<p><label>Contrasena<br>"
         "<input name=password type=password maxlength=63 style='width:100%'></label></p>"
         "<p><label>Codigo de vinculacion (6 digitos, opcional si ya esta vinculado)<br>"
         "<input name=code inputmode=numeric pattern='[0-9]{6}' maxlength=6 style='width:100%'></label></p>"
         "<button style='width:100%;padding:.6em'>Guardar y conectar</button>"
         "</form></body>";
}

void WifiPortal::handleRoot() {
  if (!server_) return;
  server_->send(200, "text/html; charset=utf-8", buildPageHtml().c_str());
}

void WifiPortal::handleSave() {
  if (!server_) return;
  String ssidArg = server_->arg("ssid");
  ssidArg.trim();
  String passArg = server_->arg("password");
  String codeArg = server_->arg("code");
  codeArg.trim();

  std::string ssid(ssidArg.c_str());
  std::string pass(passArg.c_str());
  std::string code(codeArg.c_str());
  std::string problem;

  if (!isValidSsidPassword(ssid, pass, problem)) {
    lastError_ = problem;
    server_->send(400, "text/html; charset=utf-8", buildPageHtml().c_str());
    return;
  }

  if (!code.empty()) {
    bool allDigits = (code.size() == 6);
    for (char c : code) {
      if (c < '0' || c > '9') allDigits = false;
    }
    if (!allDigits) {
      lastError_ = "El codigo de vinculacion debe tener 6 digitos.";
      server_->send(400, "text/html; charset=utf-8", buildPageHtml().c_str());
      return;
    }
  }

  if (!storage_ || !storage_->saveWifi(ssid, pass)) {
    lastError_ = "No se pudo guardar la configuracion.";
    server_->send(500, "text/html; charset=utf-8", buildPageHtml().c_str());
    return;
  }

  if (!code.empty() && onPairCode_) {
    onPairCode_(code);
  }

  creds_.ssid = ssid;
  creds_.password = pass;
  creds_.valid = true;
  lastError_.clear();
  freshCreds_ = true;
  savedInPortal_ = true;
  savedAtMs_ = millis();

  server_->send(200, "text/html; charset=utf-8",
                "<meta charset=utf-8><body style='font-family:sans-serif'>"
                "<h3>Guardado. MITTEN se conecta a la red; si falla, vuelve a abrir esta pagina.</h3>");
}

void WifiPortal::update(uint32_t nowMs) {
  pollButton(nowMs);

  if (wantPortal_ && state_ != WifiState::PROVISIONING) {
    wantPortal_ = false;
    startPortal(nowMs);
    return;
  }

  if (state_ == WifiState::PROVISIONING) {
    if (server_) server_->handleClient();
    bool timedOut = (nowMs - portalStartMs_ >= mitten_hw::PORTAL_TIMEOUT_MS);
    bool graceDone = savedInPortal_ && (nowMs - savedAtMs_ >= 1500);
    if (timedOut || graceDone) {
      stopPortal();
      retryAttempt_ = 0;
      if (creds_.valid) {
        startConnecting(nowMs);
      } else {
        state_ = WifiState::OFFLINE;
      }
    }
    return;
  }

  if (!creds_.valid) {
    state_ = WifiState::OFFLINE;
    return;
  }

  if (WiFi.status() == WL_CONNECTED) {
    if (state_ != WifiState::CONNECTED) {
      state_ = WifiState::CONNECTED;
      freshCreds_ = false;
      lastError_.clear();
      retryAttempt_ = 0;
      Serial.printf("[WIFI] Connected ip=%s rssi=%d\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
    }
    return;
  }

  if (state_ == WifiState::CONNECTED) {
    state_ = WifiState::OFFLINE;
    retryUntilMs_ = nowMs + RETRY_DELAYS_MS[0];
    return;
  }

  if (state_ == WifiState::CONNECTING) {
    wl_status_t st = WiFi.status();
    if (st == WL_CONNECT_FAILED) {
      lastError_ = "No se pudo conectar a " + creds_.ssid;
      WiFi.disconnect(false);
      if (freshCreds_) {
        freshCreds_ = false;
        wantPortal_ = true;
        state_ = WifiState::OFFLINE;
        return;
      }
      state_ = WifiState::OFFLINE;
      uint32_t delayMs = RETRY_DELAYS_MS[retryAttempt_ < 3 ? retryAttempt_ : 2];
      retryUntilMs_ = nowMs + delayMs;
      if (retryAttempt_ < 2) retryAttempt_++;
      return;
    }
    if (nowMs - connectStartMs_ >= CONNECT_TIMEOUT_MS) {
      lastError_ = "No se pudo conectar a " + creds_.ssid;
      WiFi.disconnect(false);
      if (freshCreds_) {
        freshCreds_ = false;
        wantPortal_ = true;
        state_ = WifiState::OFFLINE;
        return;
      }
      state_ = WifiState::OFFLINE;
      uint32_t delayMs = RETRY_DELAYS_MS[retryAttempt_ < 3 ? retryAttempt_ : 2];
      retryUntilMs_ = nowMs + delayMs;
      if (retryAttempt_ < 2) retryAttempt_++;
    }
    return;
  }

  if (state_ == WifiState::OFFLINE) {
    if (static_cast<int32_t>(nowMs - retryUntilMs_) >= 0) {
      startConnecting(nowMs);
    }
  }
}

} // namespace mitten_esp32
