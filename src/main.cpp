#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Adafruit_NeoPixel.h>
#include <ArduinoJson.h>
#include "Matrix.h"
#include "Storage.h"
#include "Buttons.h"
#include "Player.h"

#define LED_PIN     9
#define AP_SSID     "ESP32-RGB-AP"
#define AP_PASS     "12345678"

Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);
Storage         storage;
Buttons         buttons(storage);
Player          player(strip, storage);
WebServer       server(80);

// ---------- Base64 ----------
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
String b64enc(const uint8_t* d, size_t len) {
  String out; out.reserve(((len + 2) / 3) * 4);
  for (size_t i = 0; i < len; i += 3) {
    uint32_t b = (uint32_t)d[i] << 16;
    if (i + 1 < len) b |= (uint32_t)d[i + 1] << 8;
    if (i + 2 < len) b |= d[i + 2];
    out += B64[(b >> 18) & 0x3F];
    out += B64[(b >> 12) & 0x3F];
    out += (i + 1 < len) ? B64[(b >> 6) & 0x3F] : '=';
    out += (i + 2 < len) ? B64[b & 0x3F] : '=';
  }
  return out;
}
size_t b64dec(const char* in, uint8_t* out, size_t maxLen) {
  size_t inLen = strlen(in), j = 0;
  uint32_t buf = 0; int bits = 0;
  for (size_t i = 0; i < inLen && j < maxLen; i++) {
    char c = in[i]; int v = -1;
    if (c >= 'A' && c <= 'Z') v = c - 'A';
    else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
    else if (c >= '0' && c <= '9') v = c - '0' + 52;
    else if (c == '+') v = 62;
    else if (c == '/') v = 63;
    else if (c == '=') break;
    if (v < 0) continue;
    buf = (buf << 6) | v; bits += 6;
    if (bits >= 8) { out[j++] = (buf >> (bits - 8)) & 0xFF; bits -= 8; }
  }
  return j;
}

// ---------- API Handlers ----------
void handleRoot();

void handlePixel() {
  int x = server.arg("x").toInt(), y = server.arg("y").toInt();
  int r = server.arg("r").toInt(), g = server.arg("g").toInt(), b = server.arg("b").toInt();
  if (x >= 0 && x < MATRIX_WIDTH && y >= 0 && y < MATRIX_HEIGHT) {
    strip.setPixelColor(XY(x, y), strip.Color(constrain(r,0,255), constrain(g,0,255), constrain(b,0,255)));
    strip.show();
  }
  server.send(200, "text/plain", "OK");
}

void handleClear() { strip.clear(); strip.show(); server.send(200, "text/plain", "OK"); }

void handleBrightness() {
  strip.setBrightness(constrain(server.arg("val").toInt(), 0, 255));
  strip.show();
  server.send(200, "text/plain", "OK");
}

void handlePin() {
  int v = server.arg("val").toInt();
  if (v >= 0 && v <= 48) { strip.setPin((uint8_t)v); pinMode(v, OUTPUT); digitalWrite(v, LOW); strip.show(); }
  server.send(200, "text/plain", String(v));
}

void handleButtonPress() {
  int id = server.arg("id").toInt();
  if (id >= 0 && id < BUTTON_COUNT) player.play((uint8_t)id);
  server.send(200, "text/plain", "OK");
}

void handleImageGet() {
  int id = server.arg("id").toInt();
  if (id < 0 || id >= IMAGE_SLOTS) { server.send(400, "application/json", "{\"error\":\"bad id\"}"); return; }
  uint8_t buf[IMAGE_SIZE];
  if (!storage.getImage(id, buf)) { server.send(404, "application/json", "{\"error\":\"no image\"}"); return; }
  JsonDocument doc; doc["id"] = id; doc["data"] = b64enc(buf, IMAGE_SIZE);
  String out; serializeJson(doc, out); server.send(200, "application/json", out);
}

void handleImageSave() {
  int id = server.arg("id").toInt();
  String body = server.arg("plain");
  if (id < 0 || id >= IMAGE_SLOTS) { server.send(400, "application/json", "{\"error\":\"bad id\"}"); return; }
  JsonDocument doc; deserializeJson(doc, body);
  const char* b64 = doc["data"];
  if (!b64) { server.send(400, "application/json", "{\"error\":\"missing data\"}"); return; }
  uint8_t buf[IMAGE_SIZE];
  if (b64dec(b64, buf, IMAGE_SIZE) != IMAGE_SIZE) { server.send(400, "application/json", "{\"error\":\"bad size\"}"); return; }
  if (storage.setImage(id, buf)) server.send(200, "application/json", "{\"ok\":true}");
  else server.send(500, "application/json", "{\"error\":\"save failed\"}");
}

void handleImageList() {
  JsonDocument doc;
  JsonArray arr = doc["images"].to<JsonArray>();
  for (uint8_t i = 0; i < IMAGE_SLOTS; i++) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = i;
    o["has"] = storage.hasImage(i);
  }
  String out; serializeJson(doc, out); server.send(200, "application/json", out);
}

void handleButtonList() {
  JsonDocument doc;
  JsonArray arr = doc["buttons"].to<JsonArray>();
  for (uint8_t i = 0; i < BUTTON_COUNT; i++) {
    ButtonConfig cfg; storage.getButton(i, cfg);
    JsonObject o = arr.add<JsonObject>(); o["id"] = i; o["pin"] = cfg.pin; o["imageId"] = cfg.imageId;
  }
  String out; serializeJson(doc, out); server.send(200, "application/json", out);
}

void handleButtonSet() {
  int id = server.arg("id").toInt();
  String body = server.arg("plain");
  if (id < 0 || id >= BUTTON_COUNT) { server.send(400, "application/json", "{\"error\":\"bad id\"}"); return; }
  JsonDocument doc; deserializeJson(doc, body);
  ButtonConfig cfg; cfg.pin = doc["pin"] | 255; cfg.imageId = doc["imageId"] | 255;
  storage.setButton(id, cfg); buttons.begin(); server.send(200, "application/json", "{\"ok\":true}");
}

void handleEffectGet() {
  EffectConfig cfg; storage.getEffect(cfg);
  JsonDocument doc;
  doc["riseSpeed"] = cfg.riseSpeed; doc["fallSpeed"] = cfg.fallSpeed;
  doc["pauseMs"] = cfg.pauseMs; doc["cycles"] = cfg.cycles; doc["maxDuration"] = cfg.maxDuration;
  String out; serializeJson(doc, out); server.send(200, "application/json", out);
}

void handleEffectSet() {
  String body = server.arg("plain");
  JsonDocument doc; deserializeJson(doc, body);
  EffectConfig cfg;
  cfg.riseSpeed = doc["riseSpeed"] | 15; cfg.fallSpeed = doc["fallSpeed"] | 10;
  cfg.pauseMs = doc["pauseMs"] | 300; cfg.cycles = doc["cycles"] | 3; cfg.maxDuration = doc["maxDuration"] | 60;
  storage.setEffect(cfg); player.begin(); server.send(200, "application/json", "{\"ok\":true}");
}

void handleUIGet() {
  UIConfig cfg; storage.getUI(cfg);
  JsonDocument doc; doc["language"] = cfg.language; doc["theme"] = cfg.theme;
  String out; serializeJson(doc, out); server.send(200, "application/json", out);
}

void handleUISet() {
  String body = server.arg("plain");
  JsonDocument doc; deserializeJson(doc, body);
  UIConfig cfg; cfg.language = doc["language"] | 0; cfg.theme = doc["theme"] | 0;
  storage.setUI(cfg); server.send(200, "application/json", "{\"ok\":true}");
}

static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en" data-theme="dark">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>RGB Matrix</title>
<style>
:root{--bg:#111;--fg:#eee;--card:#222;--border:#444;--accent:#0a84ff;--btn:#333;--btn-h:#444;--grid:#333;--cell:#222}
[data-theme="light"]{--bg:#f5f5f5;--fg:#111;--card:#fff;--border:#ccc;--accent:#007aff;--btn:#e0e0e0;--btn-h:#d0d0d0;--grid:#ddd;--cell:#fff}
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:sans-serif;background:var(--bg);color:var(--fg);min-height:100vh;display:flex;flex-direction:column;align-items:center;padding:8px}
h1{font-size:1.1rem;margin-bottom:8px}
.nav{display:flex;flex-wrap:wrap;gap:4px;justify-content:center;margin-bottom:10px;max-width:420px}
.nav button{background:var(--btn);color:var(--fg);border:1px solid var(--border);border-radius:6px;padding:6px 10px;font-size:.8rem;cursor:pointer}
.nav button:hover{background:var(--btn-h)}
.nav button.active{background:var(--accent);border-color:var(--accent);color:#fff}
.screen{display:none;width:100%;max-width:420px}
.screen.active{display:block}
.panel{background:var(--card);border:1px solid var(--border);border-radius:8px;padding:10px;margin-bottom:10px}
label{font-size:.8rem;color:#888;display:block;margin:6px 0 2px}
.row{display:flex;gap:8px;align-items:center;flex-wrap:wrap;margin-bottom:6px}
input[type="color"]{width:40px;height:32px;border:none;background:none}
input[type="range"]{flex:1;min-width:80px}
input[type="number"]{width:60px;background:var(--bg);color:var(--fg);border:1px solid var(--border);border-radius:4px;padding:4px}
select{background:var(--bg);color:var(--fg);border:1px solid var(--border);border-radius:4px;padding:4px}
button{background:var(--btn);color:var(--fg);border:1px solid var(--border);border-radius:6px;padding:6px 12px;font-size:.85rem;cursor:pointer}
button:hover{background:var(--btn-h)}
button.accent{background:var(--accent);border-color:var(--accent);color:#fff}
.grid16{display:grid;grid-template-columns:repeat(16,1fr);gap:2px;width:100%;max-width:320px;margin:0 auto 10px}
.cell16{aspect-ratio:1/1;background:var(--cell);border:1px solid var(--grid);border-radius:2px;cursor:pointer}
.cell16:hover{transform:scale(1.2);border-color:var(--accent);z-index:2}
.btn-grid{display:grid;grid-template-columns:repeat(4,1fr);gap:6px}
.btn-grid button{padding:14px 4px;font-size:.8rem}
.pins-grid{display:grid;grid-template-columns:repeat(2,1fr);gap:6px}
.help-text{font-size:.85rem;line-height:1.5;color:var(--fg)}
.status{font-size:.75rem;color:#888;margin-top:4px}
</style>
</head>
<body>
<h1 id="title">🎨 RGB Matrix</h1>
<div class="nav">
  <button id="nav-remote" onclick="show('remote')">Remote</button>
  <button id="nav-library" onclick="show('library')">Library</button>
  <button id="nav-assign" onclick="show('assign')">Assign</button>
  <button id="nav-pins" onclick="show('pins')">Pins</button>
  <button id="nav-effect" onclick="show('effect')">Effect</button>
  <button id="nav-help" onclick="show('help')">Help</button>
  <button id="nav-settings" onclick="show('settings')">Settings</button>
</div>

<div id="screen-remote" class="screen active">
  <div class="panel">
    <div class="btn-grid" id="remoteBtns"></div>
    <div class="row"><label id="lbl-bri">Brightness</label><span id="briVal">64</span><input type="range" id="briRange" min="0" max="255" value="64" oninput="setBri(this.value)"></div>
    <div class="row"><label id="lbl-pin">Pin</label><input type="number" id="pinVal" value="9" min="0" max="48"><button onclick="setPin()">Apply</button></div>
  </div>
</div>

<div id="screen-library" class="screen">
  <div class="panel">
    <div class="row"><label id="lbl-slot">Slot</label><select id="libSlot" onchange="loadLibSlot()"></select><button onclick="saveLibSlot()" class="accent">Save</button><button onclick="clearLibSlot()">Clear</button></div>
    <div class="grid16" id="libGrid"></div>
    <div class="row"><input type="color" id="libColor" value="#ff0000"><button id="btnErase" onclick="toggleErase()">Eraser</button></div>
  </div>
</div>

<div id="screen-assign" class="screen">
  <div class="panel" id="assignPanel"></div>
</div>

<div id="screen-pins" class="screen">
  <div class="panel" id="pinsPanel"></div>
</div>

<div id="screen-effect" class="screen">
  <div class="panel">
    <div class="row"><label id="lbl-rise">Rise speed (ms/step)</label><input type="number" id="fxRise" value="15" min="1" max="255"></div>
    <div class="row"><label id="lbl-fall">Fall speed (ms/step)</label><input type="number" id="fxFall" value="10" min="1" max="255"></div>
    <div class="row"><label id="lbl-pause">Pause (ms)</label><input type="number" id="fxPause" value="300" min="0" max="5000"></div>
    <div class="row"><label id="lbl-cycles">Cycles</label><input type="number" id="fxCycles" value="3" min="1" max="20"></div>
    <div class="row"><label id="lbl-max">Max duration (sec)</label><input type="number" id="fxMax" value="60" min="1" max="60"></div>
    <button onclick="saveEffect()" class="accent">Save Effect</button>
  </div>
</div>

<div id="screen-help" class="screen">
  <div class="panel help-text" id="helpText"></div>
</div>

<div id="screen-settings" class="screen">
  <div class="panel">
    <div class="row"><label id="lbl-lang">Language</label><select id="selLang" onchange="changeLang()"><option value="en">English</option><option value="ua">Українська</option></select></div>
    <div class="row"><label id="lbl-theme">Theme</label><select id="selTheme" onchange="changeTheme()"><option value="dark">Dark</option><option value="light">Light</option></select></div>
    <button onclick="saveSettings()" class="accent">Save</button>
  </div>
</div>

<script>
const T={
en:{remote:"Remote",library:"Library",assign:"Assign",pins:"Pins",effect:"Effect",help:"Help",settings:"Settings",draw:"Draw",erase:"Erase",clear:"Clear",save:"Save",load:"Load",brightness:"Brightness",pin:"Pin",language:"Language",theme:"Theme",apply:"Apply",press:"Press",slot:"Slot",image:"Image",none:"None",riseSpeed:"Rise speed",fallSpeed:"Fall speed",pause:"Pause",cycles:"Cycles",maxDuration:"Max duration (sec)",sec:"sec",helpText:"<b>RGB Matrix Controller</b><br><br>1. <b>Remote</b> – press virtual buttons to trigger images.<br>2. <b>Library</b> – draw and save 16×16 images into 20 slots.<br>3. <b>Assign</b> – link a saved image to each physical button.<br>4. <b>Pins</b> – map each button to a GPIO pin.<br>5. <b>Effect</b> – adjust pulse rise/fall speed, pause and duration.<br>6. Pressing a button interrupts previous playback with a smooth fade."},
ua:{remote:"Пульт",library:"Бібліотека",assign:"Назначення",pins:"Піни",effect:"Ефект",help:"Довідка",settings:"Налаштування",draw:"Малювати",erase:"Гумка",clear:"Очистити",save:"Зберегти",load:"Завантажити",brightness:"Яскравість",pin:"Пін",language:"Мова",theme:"Тема",apply:"Застосувати",press:"Натиснути",slot:"Слот",image:"Зображення",none:"Немає",riseSpeed:"Швидкість наростання",fallSpeed:"Швидкість згасання",pause:"Пауза",cycles:"Цикли",maxDuration:"Макс. тривалість (сек)",sec:"сек",helpText:"<b>Контролер RGB-матриці</b><br><br>1. <b>Пульт</b> – натискайте віртуальні кнопки для запуску зображень.<br>2. <b>Бібліотека</b> – малюйте та зберігайте зображення 16×16 у 20 слотах.<br>3. <b>Назначення</b> – прив'яжіть збережене зображення до кожної фізичної кнопки.<br>4. <b>Піни</b> – зіставте кожну кнопку з GPIO-піном.<br>5. <b>Ефект</b> – налаштуйте швидкість наростання/згасання, паузу та тривалість.<br>6. Натискання кнопки перериває попереднє відтворення з плавним затуханням."}
};
let lang='en',theme='dark',isErasing=false;
let libData=new Uint8Array(768);
let libSlot=0;

function t(k){return T[lang][k]||k;}
function tr(){
  document.getElementById('nav-remote').textContent=t('remote');
  document.getElementById('nav-library').textContent=t('library');
  document.getElementById('nav-assign').textContent=t('assign');
  document.getElementById('nav-pins').textContent=t('pins');
  document.getElementById('nav-effect').textContent=t('effect');
  document.getElementById('nav-help').textContent=t('help');
  document.getElementById('nav-settings').textContent=t('settings');
  document.getElementById('lbl-bri').textContent=t('brightness');
  document.getElementById('lbl-pin').textContent=t('pin');
  document.getElementById('lbl-slot').textContent=t('slot');
  document.getElementById('btnErase').textContent=t('erase');
  document.getElementById('lbl-rise').textContent=t('riseSpeed');
  document.getElementById('lbl-fall').textContent=t('fallSpeed');
  document.getElementById('lbl-pause').textContent=t('pause');
  document.getElementById('lbl-cycles').textContent=t('cycles');
  document.getElementById('lbl-max').textContent=t('maxDuration');
  document.getElementById('lbl-lang').textContent=t('language');
  document.getElementById('lbl-theme').textContent=t('theme');
  document.getElementById('helpText').innerHTML=t('helpText');
}
function show(id){
  document.querySelectorAll('.screen').forEach(s=>s.classList.remove('active'));
  document.getElementById('screen-'+id).classList.add('active');
  document.querySelectorAll('.nav button').forEach(b=>b.classList.remove('active'));
  document.getElementById('nav-'+id).classList.add('active');
  if(id==='library') initLibGrid();
  if(id==='assign') renderAssign();
  if(id==='pins') renderPins();
  if(id==='effect') loadEffect();
}

// Grids
function makeGrid(id,cb){
  const g=document.getElementById(id);g.innerHTML='';
  for(let y=0;y<16;y++)for(let x=0;x<16;x++){
    const d=document.createElement('div');d.className='cell16';
    d.dataset.x=x;d.dataset.y=y;
    d.addEventListener('mousedown',e=>{if(cb)cb(x,y,e);});
    d.addEventListener('mouseenter',e=>{if(e.buttons&&cb)cb(x,y,e);});
    g.appendChild(d);
  }
}
function initLibGrid(){
  const g=document.getElementById('libGrid');
  if(g.children.length) return;
  makeGrid('libGrid',(x,y,e)=>{
    const idx=(y*16+x)*3;
    if(isErasing||e.shiftKey){libData[idx]=libData[idx+1]=libData[idx+2]=0;}
    else{const c=document.getElementById('libColor').value;libData[idx]=parseInt(c.substr(1,2),16);libData[idx+1]=parseInt(c.substr(3,2),16);libData[idx+2]=parseInt(c.substr(5,2),16);}
    drawLibGrid();
  });
}
function drawLibGrid(){
  document.querySelectorAll('#libGrid .cell16').forEach(d=>{
    const x=+d.dataset.x,y=+d.dataset.y,idx=(y*16+x)*3;
    d.style.background='rgb('+libData[idx]+','+libData[idx+1]+','+libData[idx+2]+')';
  });
}
function toggleErase(){isErasing=!isErasing;document.getElementById('btnErase').classList.toggle('accent',isErasing);}

// Remote buttons
(function(){
  const c=document.getElementById('remoteBtns');
  for(let i=0;i<20;i++){
    const b=document.createElement('button');
    b.textContent='Btn '+(i+1);
    b.onclick=()=>fetch('/api/button/press?id='+i);
    c.appendChild(b);
  }
})();

// API helpers
function api(url,opts){return fetch(url,opts).then(r=>r.json().catch(()=>r.text()));}
function setBri(v){document.getElementById('briVal').textContent=v;fetch('/api/brightness?val='+v);}
function setPin(){const v=document.getElementById('pinVal').value;fetch('/api/pin?val='+v);}

// Library
(function(){
  const s=document.getElementById('libSlot');
  for(let i=0;i<20;i++){const o=document.createElement('option');o.value=i;o.textContent='Slot '+(i+1);s.appendChild(o);}
})();
function loadLibSlot(){
  libSlot=+document.getElementById('libSlot').value;
  api('/api/image/get?id='+libSlot).then(d=>{
    if(d.data){
      const dec=atob(d.data);
      for(let i=0;i<768;i++)libData[i]=dec.charCodeAt(i);
    }else{libData.fill(0);}
    drawLibGrid();
  });
}
function saveLibSlot(){
  let s='';for(let i=0;i<768;i++)s+=String.fromCharCode(libData[i]);
  api('/api/image/save?id='+libSlot,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({data:btoa(s)})}).then(()=>alert('Saved'));
}
function clearLibSlot(){libData.fill(0);drawLibGrid();}

// Assign
let assignData=[],imageList=[];
function renderAssign(){
  const p=document.getElementById('assignPanel');p.innerHTML='';
  api('/api/button/list').then(bd=>{assignData=bd.buttons||[];
    assignData.forEach(btn=>{
      const row=document.createElement('div');row.className='row';
      row.innerHTML='<span>Btn '+(btn.id+1)+'</span><select id="as-img-'+btn.id+'">'+genImgOpts(btn.imageId)+'</select>';
      p.appendChild(row);
    });
    const sv=document.createElement('button');sv.textContent=t('save');sv.className='accent';sv.onclick=saveAssign;
    p.appendChild(sv);
  });
}
function genImgOpts(sel){
  let o='<option value="255">'+t('none')+'</option>';
  for(let i=0;i<20;i++)o+='<option value="'+i+'"'+(i===sel?' selected':'')+'>Slot '+(i+1)+'</option>';
  return o;
}
function saveAssign(){
  assignData.forEach(btn=>{
    const v=+document.getElementById('as-img-'+btn.id).value;
    api('/api/button/set?id='+btn.id,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({pin:btn.pin,imageId:v})});
  });
}

// Pins
function renderPins(){
  const p=document.getElementById('pinsPanel');p.innerHTML='';
  api('/api/button/list').then(bd=>{
    bd.buttons.forEach(btn=>{
      const row=document.createElement('div');row.className='row';
      row.innerHTML='<span>Btn '+(btn.id+1)+'</span><input type="number" id="pin-'+btn.id+'" value="'+(btn.pin===255?'':btn.pin)+'" min="0" max="48">';
      p.appendChild(row);
    });
    const sv=document.createElement('button');sv.textContent=t('save');sv.className='accent';sv.onclick=savePins;
    p.appendChild(sv);
  });
}
function savePins(){
  assignData.forEach(btn=>{
    const v=document.getElementById('pin-'+btn.id).value;
    const pin=v===''?255:+v;
    api('/api/button/set?id='+btn.id,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({pin:pin,imageId:btn.imageId})});
  });
}

// Effect
function loadEffect(){
  api('/api/effect/get').then(d=>{
    document.getElementById('fxRise').value=d.riseSpeed;
    document.getElementById('fxFall').value=d.fallSpeed;
    document.getElementById('fxPause').value=d.pauseMs;
    document.getElementById('fxCycles').value=d.cycles;
    document.getElementById('fxMax').value=d.maxDuration;
  });
}
function saveEffect(){
  const body=JSON.stringify({
    riseSpeed:+document.getElementById('fxRise').value,
    fallSpeed:+document.getElementById('fxFall').value,
    pauseMs:+document.getElementById('fxPause').value,
    cycles:+document.getElementById('fxCycles').value,
    maxDuration:+document.getElementById('fxMax').value
  });
  api('/api/effect/set',{method:'POST',headers:{'Content-Type':'application/json'},body:body}).then(()=>alert('Saved'));
}

// Settings
function changeLang(){lang=document.getElementById('selLang').value;tr();}
function changeTheme(){theme=document.getElementById('selTheme').value;document.documentElement.setAttribute('data-theme',theme);}
function saveSettings(){
  api('/api/ui/set',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({language:lang==='en'?0:1,theme:theme==='dark'?0:1})});
}
function loadSettings(){
  api('/api/ui/get').then(d=>{
    lang=d.language===0?'en':'ua';
    theme=d.theme===0?'dark':'light';
    document.getElementById('selLang').value=lang;
    document.getElementById('selTheme').value=theme;
    document.documentElement.setAttribute('data-theme',theme);
    tr();
  });
}

// Init
loadSettings();
show('remote');
</script>
</body>
</html>
)rawliteral";

void handleRoot() {
  server.send_P(200, "text/html; charset=utf-8", INDEX_HTML);
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println(F("\nESP32-S3 16×16 RGB Matrix — AP Mode"));

  strip.begin();
  strip.setBrightness(64);
  strip.clear();
  strip.show();

  storage.begin();
  storage.initDefaults();
  buttons.begin();
  player.begin();

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  Serial.print(F("AP SSID: ")); Serial.println(AP_SSID);
  Serial.print(F("AP IP:   ")); Serial.println(WiFi.softAPIP());

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/pixel", HTTP_GET, handlePixel);
  server.on("/api/clear", HTTP_GET, handleClear);
  server.on("/api/brightness", HTTP_GET, handleBrightness);
  server.on("/api/pin", HTTP_GET, handlePin);
  server.on("/api/button/press", HTTP_GET, handleButtonPress);
  server.on("/api/image/get", HTTP_GET, handleImageGet);
  server.on("/api/image/save", HTTP_POST, handleImageSave);
  server.on("/api/image/list", HTTP_GET, handleImageList);
  server.on("/api/button/list", HTTP_GET, handleButtonList);
  server.on("/api/button/set", HTTP_POST, handleButtonSet);
  server.on("/api/effect/get", HTTP_GET, handleEffectGet);
  server.on("/api/effect/set", HTTP_POST, handleEffectSet);
  server.on("/api/ui/get", HTTP_GET, handleUIGet);
  server.on("/api/ui/set", HTTP_POST, handleUISet);
  server.begin();

  Serial.println(F("Web server started. Open http://192.168.4.1"));
}

void loop() {
  server.handleClient();

  int btn = buttons.update();
  if (btn >= 0) {
    Serial.printf("Button %d pressed\n", btn);
    player.play((uint8_t)btn);
  }

  player.update();
}
