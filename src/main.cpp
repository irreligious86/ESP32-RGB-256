#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Adafruit_NeoPixel.h>
#include <SPIFFS.h>
#include <ArduinoJson.h>

// ---------- Storage constants ----------
#define BUTTON_COUNT 20
#define IMAGE_SLOTS  20
#define IMAGE_SIZE   (16 * 16 * 3)   // 768 bytes (16x16 RGB)
#define CONFIG_MAGIC 0x52474221UL   // 'RGB!' signature

// ---------- Data structures ----------
struct ButtonConfig {
  uint8_t pin;      // GPIO pin number (255 = not assigned)
  uint8_t imageId;  // Image slot 0..19 (255 = not assigned)
};

struct UIConfig {
  uint8_t language; // 0 = English, 1 = Ukrainian
  uint8_t theme;    // 0 = Dark, 1 = Light
};

struct DeviceConfig {
  uint32_t magic;                   // validation signature
  ButtonConfig buttons[BUTTON_COUNT];
  UIConfig ui;
};

// ---------- Global storage variables ----------
DeviceConfig gConfig;
uint8_t gImageBuf[IMAGE_SIZE];   // one temporary 16x16 image buffer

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

// ---------- Storage helpers ----------
bool initStorage() {
  if (!SPIFFS.begin(true)) {
    Serial.println(F("SPIFFS mount failed"));
    return false;
  }
  Serial.println(F("SPIFFS mounted OK"));
  return true;
}

bool loadConfig() {
  File f = SPIFFS.open("/config.bin", "r");
  if (!f) return false;
  size_t len = f.read((uint8_t*)&gConfig, sizeof(DeviceConfig));
  f.close();
  if (len != sizeof(DeviceConfig) || gConfig.magic != CONFIG_MAGIC) {
    return false;   // file missing, corrupt, or wrong format
  }
  return true;
}

void saveConfig() {
  File f = SPIFFS.open("/config.bin", "w");
  if (!f) return;
  f.write((uint8_t*)&gConfig, sizeof(DeviceConfig));
  f.close();
}

void initDefaults() {
  memset(&gConfig, 0, sizeof(DeviceConfig));
  gConfig.magic = CONFIG_MAGIC;
  for (uint8_t i = 0; i < BUTTON_COUNT; i++) {
    gConfig.buttons[i].pin = 255;      // not assigned
    gConfig.buttons[i].imageId = 255;  // not assigned
  }
  gConfig.ui.language = 0;   // English
  gConfig.ui.theme = 0;      // Dark
  saveConfig();
  Serial.println(F("Default config created"));
}

bool loadImage(uint8_t slot, uint8_t* buf) {
  if (slot >= IMAGE_SLOTS || !buf) return false;
  char path[16];
  snprintf(path, sizeof(path), "/img_%02u.bin", slot);
  File f = SPIFFS.open(path, "r");
  if (!f) return false;
  size_t len = f.read(buf, IMAGE_SIZE);
  f.close();
  return len == IMAGE_SIZE;
}

bool saveImage(uint8_t slot, const uint8_t* buf) {
  if (slot >= IMAGE_SLOTS || !buf) return false;
  char path[16];
  snprintf(path, sizeof(path), "/img_%02u.bin", slot);
  File f = SPIFFS.open(path, "w");
  if (!f) return false;
  size_t len = f.write(buf, IMAGE_SIZE);
  f.close();
  return len == IMAGE_SIZE;
}

// ---------- Color utility ----------
static void hsvToRgb(uint8_t h, uint8_t s, uint8_t v, uint8_t& r, uint8_t& g, uint8_t& b) {
  uint8_t region = h / 43;
  uint8_t remainder = (h - (region * 43)) * 6;
  uint8_t p = (v * (255 - s)) >> 8;
  uint8_t q = (v * (255 - ((s * remainder) >> 8))) >> 8;
  uint8_t t = (v * (255 - ((s * (255 - remainder)) >> 8))) >> 8;
  switch (region) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
  }
}

bool hasImage(uint8_t slot) {
  if (slot >= IMAGE_SLOTS) return false;
  char path[16];
  snprintf(path, sizeof(path), "/img_%02u.bin", slot);
  return SPIFFS.exists(path);
}

// ---------- Default image generators ----------
void generateHeart() {
  memset(gImageBuf, 0, IMAGE_SIZE);
  for (uint8_t y = 0; y < 16; y++) {
    for (uint8_t x = 0; x < 16; x++) {
      float u = (x - 7.5f) / 3.8f;
      float v = -(y - 6.0f) / 3.8f;   // flip Y so heart points up
      float a = u * u + v * v - 1.0f;
      if (a * a * a - u * u * v * v * v <= 0.0f) {
        uint16_t idx = (y * 16 + x) * 3;
        gImageBuf[idx + 0] = 255;   // R
        gImageBuf[idx + 1] = 0;     // G
        gImageBuf[idx + 2] = 0;     // B
      }
    }
  }
}

void generateSmiley() {
  memset(gImageBuf, 0, IMAGE_SIZE);
  for (uint8_t y = 0; y < 16; y++) {
    for (uint8_t x = 0; x < 16; x++) {
      uint16_t idx = (y * 16 + x) * 3;
      float dx = x - 7.5f;
      float dy = y - 7.5f;
      float dist = dx * dx + dy * dy;
      if (dist <= 30.0f) {
        gImageBuf[idx + 0] = 255;   // yellow face
        gImageBuf[idx + 1] = 255;
        gImageBuf[idx + 2] = 0;
      }
    }
  }
  // eyes (black)
  auto setPix = [&](uint8_t px, uint8_t py) {
    uint16_t i = (py * 16 + px) * 3;
    gImageBuf[i] = gImageBuf[i + 1] = gImageBuf[i + 2] = 0;
  };
  setPix(5, 5); setPix(6, 5);
  setPix(10, 5); setPix(11, 5);
  // mouth (black arc)
  for (uint8_t x = 5; x <= 10; x++) setPix(x, 10);
  setPix(4, 9); setPix(11, 9);
}

void generateRainbow() {
  memset(gImageBuf, 0, IMAGE_SIZE);
  for (uint8_t y = 0; y < 16; y++) {
    for (uint8_t x = 0; x < 16; x++) {
      uint8_t hue = x * 16;   // 0..240 across the width
      uint8_t r, g, b;
      hsvToRgb(hue, 255, 255, r, g, b);
      uint16_t idx = (y * 16 + x) * 3;
      gImageBuf[idx + 0] = r;
      gImageBuf[idx + 1] = g;
      gImageBuf[idx + 2] = b;
    }
  }
}

void initDefaultImages() {
  if (!hasImage(0)) { generateHeart();   saveImage(0, gImageBuf); Serial.println(F("Default: slot 0 = heart")); }
  if (!hasImage(1)) { generateSmiley();  saveImage(1, gImageBuf); Serial.println(F("Default: slot 1 = smiley")); }
  if (!hasImage(2)) { generateRainbow(); saveImage(2, gImageBuf); Serial.println(F("Default: slot 2 = rainbow")); }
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

  initStorage();
  if (!loadConfig()) {
    initDefaults();
  }
  initDefaultImages();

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
