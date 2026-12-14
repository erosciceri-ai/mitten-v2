#include "remote_server.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFi.h>

namespace mitten_esp32 {

namespace {

const char REMOTE_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="es"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<title>MITTEN Control</title>
<style>
  *{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
  body{margin:0;background:#0a0d12;color:#e5e7eb;font-family:system-ui,-apple-system,sans-serif;padding:14px;min-height:100vh}
  .top{display:flex;align-items:center;justify-content:space-between;margin-bottom:14px;gap:8px}
  h1{margin:0;font-size:18px;font-weight:700;color:#93c5fd;letter-spacing:.4px}
  .row{display:flex;gap:8px}
  .pill{background:#161c26;border:1px solid #283244;color:#cbd5e1;border-radius:10px;padding:8px 12px;font-size:13px;font-weight:600;cursor:pointer}
  .pill.on{border-color:#22c55e;color:#86efac}
  .grid{display:grid;grid-template-columns:1fr;gap:12px}
  button.gbtn{width:100%;min-height:74px;border-radius:16px;border:1px solid #243044;background:#131923;color:#f8fafc;
    display:flex;align-items:center;justify-content:space-between;padding:16px 20px;font-size:22px;font-weight:700;cursor:pointer;
    transition:transform .06s,background .12s,border-color .12s}
  button.gbtn:active,button.gbtn.hit{transform:scale(.98);background:#1d4ed8;border-color:#60a5fa}
  .trk{font-size:13px;font-weight:600;color:#94a3b8;background:#0b1018;padding:5px 10px;border-radius:999px}
  #st{margin-top:14px;text-align:center;font-size:13px;color:#64748b;min-height:18px}
</style></head><body>
<div class="top">
  <h1>MITTEN</h1>
  <div class="row">
    <button id="modeBtn" class="pill" onclick="toggleMode()">Manual</button>
    <button class="pill" onclick="load()">&#8635;</button>
  </div>
</div>
<div id="grid" class="grid"></div>
<div id="st">Cargando gestos...</div>
<script>
let autoMode=false;
async function load(){
  const st=document.getElementById('st');
  try{
    const r=await fetch('/api/gestures',{cache:'no-store'});
    const d=await r.json();
    autoMode=!!d.auto;
    const mb=document.getElementById('modeBtn');
    mb.textContent=autoMode?'Auto':'Manual';
    mb.className='pill'+(autoMode?' on':'');
    const g=document.getElementById('grid');
    g.innerHTML='';
    const list=(d.gestures&&d.gestures.length)?d.gestures:[
      {id:0,track:1,name:'Pista 1'},{id:0,track:2,name:'Pista 2'},{id:0,track:3,name:'Pista 3'},
      {id:0,track:4,name:'Pista 4'},{id:0,track:5,name:'Pista 5'}
    ];
    list.forEach(item=>{
      const b=document.createElement('button');
      b.className='gbtn';
      b.innerHTML='<span>'+esc(item.name||('Gesto '+item.track))+'</span><span class="trk">#'+item.track+'</span>';
      b.onclick=()=>fire(item.track,item.id,b,item.name||('Pista '+item.track));
      g.appendChild(b);
    });
    st.textContent=d.gestures.length?(d.gestures.length+' gestos sincronizados'):'Sin gestos sincronizados (usando pistas 1-5)';
  }catch(e){st.textContent='Sin conexion con el guante';}
}
function esc(s){return String(s).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));}
async function fire(track,id,btn,label){
  btn.classList.add('hit');
  setTimeout(()=>btn.classList.remove('hit'),260);
  const st=document.getElementById('st');
  st.textContent='Reproduciendo: '+label+'...';
  try{
    const r=await fetch('/api/play?track='+track+'&id='+id,{method:'POST'});
    const d=await r.json();
    st.textContent=d.ok?('OK: '+label):('Sin audio en pista '+track);
  }catch(e){st.textContent='Error al enviar';}
}
async function toggleMode(){
  const next=autoMode?0:1;
  try{
    await fetch('/api/mode?auto='+next,{method:'POST'});
    load();
  }catch(e){}
}
load();
</script></body></html>)HTML";

} // namespace

RemoteServer::RemoteServer(WifiPortal* wifi, mitten::FirmwareDispatcher* dispatcher)
    : wifi_(wifi), dispatcher_(dispatcher) {}

void RemoteServer::start() {
  if (running_) return;
  server_.reset(new WebServer(80));
  server_->on("/", HTTP_GET, [this]() { handleIndex(); });
  server_->on("/api/gestures", HTTP_GET, [this]() { handleGestures(); });
  server_->on("/api/play", HTTP_POST, [this]() { handlePlay(); });
  server_->on("/api/play", HTTP_GET, [this]() { handlePlay(); });
  server_->on("/api/mode", HTTP_POST, [this]() { handleMode(); });
  server_->onNotFound([this]() { handleIndex(); });
  server_->begin();
  running_ = true;
  Serial.printf("[REMOTE] Control movil listo en http://%s/\n", WiFi.localIP().toString().c_str());
}

void RemoteServer::stop() {
  if (!running_) return;
  if (server_) {
    server_->stop();
    server_.reset();
  }
  running_ = false;
}

void RemoteServer::update() {
  if (!wifi_ || !dispatcher_) return;
  bool shouldRun = (wifi_->state() == WifiState::CONNECTED);
  if (shouldRun && !running_) {
    start();
  } else if (!shouldRun && running_) {
    stop();
  }
  if (running_ && server_) {
    server_->handleClient();
  }
}

void RemoteServer::handleIndex() {
  if (!server_) return;
  server_->send_P(200, "text/html; charset=utf-8", REMOTE_HTML);
}

void RemoteServer::handleGestures() {
  if (!server_ || !dispatcher_) return;
  JsonDocument doc;
  doc["auto"] = dispatcher_->autoRecognitionEnabled();
  JsonArray arr = doc["gestures"].to<JsonArray>();
  for (const auto& g : dispatcher_->recognizer().gestures()) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = g.id;
    o["track"] = g.audioTrack;
    o["name"] = g.name.empty() ? (std::string("Gesto ") + std::to_string(g.audioTrack)) : g.name;
  }
  String out;
  serializeJson(doc, out);
  server_->send(200, "application/json; charset=utf-8", out);
}

void RemoteServer::handlePlay() {
  if (!server_ || !dispatcher_) return;
  int track = server_->arg("track").toInt();
  int32_t gid = static_cast<int32_t>(server_->arg("id").toInt());
  bool ok = dispatcher_->triggerManualPlay(track, gid);
  JsonDocument doc;
  doc["ok"] = ok;
  doc["track"] = track;
  doc["id"] = gid;
  String out;
  serializeJson(doc, out);
  server_->send(ok ? 200 : 400, "application/json; charset=utf-8", out);
}

void RemoteServer::handleMode() {
  if (!server_ || !dispatcher_) return;
  bool en = (server_->arg("auto").toInt() != 0);
  dispatcher_->setAutoRecognitionEnabled(en);
  JsonDocument doc;
  doc["auto"] = dispatcher_->autoRecognitionEnabled();
  String out;
  serializeJson(doc, out);
  server_->send(200, "application/json; charset=utf-8", out);
}

} // namespace mitten_esp32
