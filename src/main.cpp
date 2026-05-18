#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Adafruit_NeoPixel.h>

// ---------- Matrix ----------
#define MATRIX_WIDTH  16
#define MATRIX_HEIGHT 16
#define NUM_LEDS      (MATRIX_WIDTH * MATRIX_HEIGHT)
#define MATRIX_LAYOUT 1       // 1=зигзаг, 0=линейная
#define DEFAULT_PIN   9       // GPIO по умолчанию

#define AP_SSID  "ESP32-RGB-AP"
#define AP_PASS  "12345678"

uint8_t currentPin = DEFAULT_PIN;
Adafruit_NeoPixel strip(NUM_LEDS, currentPin, NEO_GRB + NEO_KHZ800);

uint8_t gBrightness = 64;
WebServer server(80);

// ---------- XY ----------
static inline uint16_t XY(uint8_t x, uint8_t y) {
  if (x >= MATRIX_WIDTH)  x = MATRIX_WIDTH - 1;
  if (y >= MATRIX_HEIGHT) y = MATRIX_HEIGHT - 1;
  x = (MATRIX_WIDTH - 1) - x;   // horizontal flip (mirror left-right)
#if MATRIX_LAYOUT == 1
  if (y & 1) return (y + 1) * MATRIX_WIDTH - 1 - x;
  else       return y * MATRIX_WIDTH + x;
#else
  return y * MATRIX_WIDTH + x;
#endif
}

// ---------- HTML ----------
static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="ru">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>16×16 RGB Matrix</title>
<style>
  * { box-sizing: border-box; }
  body {
    font-family: sans-serif; background: #111; color: #eee;
    margin: 0; padding: 16px; display: flex; flex-direction: column; align-items: center;
  }
  h1 { font-size: 1.2rem; margin: 0 0 10px; }
  #grid {
    display: grid; grid-template-columns: repeat(16, 1fr); gap: 3px;
    width: min(90vw, 400px); margin-bottom: 14px;
  }
  .cell {
    aspect-ratio: 1/1; background: #222; border: 1px solid #333;
    border-radius: 3px; cursor: pointer; transition: transform .05s;
  }
  .cell:hover { transform: scale(1.15); border-color: #888; z-index: 2; }
  .panel {
    display: flex; flex-wrap: wrap; gap: 10px;
    justify-content: center; align-items: center; max-width: 420px;
  }
  label { font-size: 0.85rem; color: #aaa; }
  input[type="color"] { width: 48px; height: 36px; border: none; background: none; cursor: pointer; }
  input[type="range"] { width: 100px; }
  input[type="number"] {
    width: 60px; background: #222; color: #eee;
    border: 1px solid #555; border-radius: 4px; padding: 4px; text-align: center;
  }
  button {
    background: #333; color: #eee; border: 1px solid #555;
    border-radius: 6px; padding: 8px 14px; font-size: 0.9rem; cursor: pointer;
  }
  button:hover { background: #444; }
  button.active { background: #0a84ff; border-color: #0a84ff; color: #fff; }
  .info { font-size: 0.75rem; color: #666; margin-top: 8px; text-align: center; }
</style>
</head>
<body>
<h1>🎨 16×16 RGB Matrix</h1>
<div id="grid"></div>

<div class="panel">
  <label>Цвет</label>
  <input type="color" id="picker" value="#ff0000">

  <button id="btnErase" onclick="toggleErase()">Ластик</button>
  <button onclick="clearAll()">Очистить</button>

  <label>Ярк: <span id="briVal">64</span></label>
  <input type="range" id="briRange" min="0" max="255" value="64"
         oninput="setBri(this.value)">

  <label>Пин</label>
  <input type="number" id="pinVal" value="9" min="0" max="48">
  <button onclick="setPin()">OK</button>
</div>

<div class="info">
  Клик — закрасить &bull; Shift+клик — стереть<br>
  SSID: ESP32-RGB-AP &bull; IP: 192.168.4.1
</div>

<script>
const W = 16, H = 16;
let currentColor = '#ff0000';
let isEraser = false;
let isDrawing = false;

const grid = document.getElementById('grid');
for (let y = 0; y < H; y++) {
  for (let x = 0; x < W; x++) {
    const d = document.createElement('div');
    d.className = 'cell';
    d.dataset.x = x;
    d.dataset.y = y;
    d.addEventListener('mousedown', e => { isDrawing = true; paint(x, y, e); });
    d.addEventListener('mouseenter', e => { if (isDrawing) paint(x, y, e); });
    d.addEventListener('mouseup', () => { isDrawing = false; });
    grid.appendChild(d);
  }
}
document.body.addEventListener('mouseup', () => { isDrawing = false; });

document.getElementById('picker').addEventListener('input', e => {
  currentColor = e.target.value;
  isEraser = false;
  document.getElementById('btnErase').classList.remove('active');
});

function hexToRgb(hex) {
  const r = parseInt(hex.substr(1,2), 16);
  const g = parseInt(hex.substr(3,2), 16);
  const b = parseInt(hex.substr(5,2), 16);
  return [r, g, b];
}

function paint(x, y, e) {
  let r, g, b, color;
  if (isEraser || (e && e.shiftKey)) {
    r = g = b = 0; color = '#222';
  } else {
    [r, g, b] = hexToRgb(currentColor); color = currentColor;
  }
  const cell = document.querySelector(`.cell[data-x="${x}"][data-y="${y}"]`);
  if (cell) cell.style.background = color;
  fetch(`/api/pixel?x=${x}&y=${y}&r=${r}&g=${g}&b=${b}`);
}

function toggleErase() {
  isEraser = !isEraser;
  document.getElementById('btnErase').classList.toggle('active', isEraser);
}

function clearAll() {
  fetch('/api/clear');
  document.querySelectorAll('.cell').forEach(c => c.style.background = '#222');
}

function setBri(v) {
  document.getElementById('briVal').innerText = v;
  fetch('/api/brightness?val=' + v);
}

function setPin() {
  const v = document.getElementById('pinVal').value;
  fetch('/api/pin?val=' + v).then(r => r.text()).then(p => console.log('Pin set to', p));
}
</script>
</body>
</html>
)rawliteral";

// ---------- Handlers ----------
void handleRoot() {
  server.send_P(200, "text/html; charset=utf-8", INDEX_HTML);
}

void handlePixel() {
  int x = server.arg("x").toInt();
  int y = server.arg("y").toInt();
  int r = server.arg("r").toInt();
  int g = server.arg("g").toInt();
  int b = server.arg("b").toInt();
  if (x >= 0 && x < MATRIX_WIDTH && y >= 0 && y < MATRIX_HEIGHT) {
    strip.setPixelColor(XY(x, y),
      strip.Color(constrain(r,0,255), constrain(g,0,255), constrain(b,0,255)));
    strip.show();
  }
  server.send(200, "text/plain", "OK");
}

void handleClear() {
  strip.clear();
  strip.show();
  server.send(200, "text/plain", "OK");
}

void handleBrightness() {
  int v = server.arg("val").toInt();
  gBrightness = constrain(v, 0, 255);
  strip.setBrightness(gBrightness);
  strip.show();
  server.send(200, "text/plain", "OK");
}

void handlePin() {
  int v = server.arg("val").toInt();
  if (v >= 0 && v <= 48) {
    currentPin = (uint8_t)v;
    strip.setPin(currentPin);
    pinMode(currentPin, OUTPUT);
    digitalWrite(currentPin, LOW);
    strip.show();
  }
  server.send(200, "text/plain", String(currentPin));
}

// ---------- Setup / Loop ----------
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println(F("\nESP32-S3 16x16 RGB Matrix — AP Mode"));

  strip.begin();
  strip.setBrightness(gBrightness);
  strip.clear();
  strip.show();

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);

  IPAddress ip = WiFi.softAPIP();
  Serial.print(F("AP SSID: ")); Serial.println(AP_SSID);
  Serial.print(F("AP IP:   ")); Serial.println(ip);

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/pixel", HTTP_GET, handlePixel);
  server.on("/api/clear", HTTP_GET, handleClear);
  server.on("/api/brightness", HTTP_GET, handleBrightness);
  server.on("/api/pin", HTTP_GET, handlePin);
  server.begin();

  Serial.println(F("Web server started. Open http://192.168.4.1"));
}

void loop() {
  server.handleClient();
}
