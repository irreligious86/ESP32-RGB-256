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
#define CONFIG_MAGIC 0x52474222UL   // 'RGB!' signature v2 (added effects)

// ---------- Data structures ----------
struct ButtonConfig {
  uint8_t pin;      // GPIO pin number (255 = not assigned)
  uint8_t imageId;  // Image slot 0..19 (255 = not assigned)
};

struct UIConfig {
  uint8_t language; // 0 = English, 1 = Ukrainian
  uint8_t theme;    // 0 = Dark, 1 = Light
};

struct EffectConfig {
  uint16_t fadeInMs;
  uint16_t fadeOutMs;
  uint16_t pauseMs;
  uint8_t  cycles;
  uint16_t maxDurationMs;
};

struct DeviceConfig {
  uint32_t magic;                   // validation signature
  ButtonConfig buttons[BUTTON_COUNT];
  UIConfig ui;
  EffectConfig effects;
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

// ---------- Effect engine ----------
enum EffectState { EFF_IDLE, EFF_FADE_IN, EFF_SHOW, EFF_FADE_OUT, EFF_PAUSE };
EffectState gEffState = EFF_IDLE;
unsigned long gEffTimer = 0;
uint8_t  gEffCycle = 0;
uint8_t  gEffBuf[IMAGE_SIZE];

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
static inline void setPixel(uint8_t* buf, uint8_t x, uint8_t y, uint8_t r, uint8_t g, uint8_t b) {
  if (x >= 16 || y >= 16) return;
  uint16_t idx = (y * 16 + x) * 3;
  buf[idx] = r; buf[idx + 1] = g; buf[idx + 2] = b;
}

void generateHeart() {
  memset(gImageBuf, 0, IMAGE_SIZE);
  for (uint8_t y = 0; y < 16; y++) {
    for (uint8_t x = 0; x < 16; x++) {
      float u = (x - 7.5f) / 3.8f;
      float v = -(y - 6.0f) / 3.8f;
      float a = u * u + v * v - 1.0f;
      if (a * a * a - u * u * v * v * v <= 0.0f) {
        setPixel(gImageBuf, x, y, 255, 0, 0);
      }
    }
  }
}

void generateSmiley() {
  memset(gImageBuf, 0, IMAGE_SIZE);
  for (uint8_t y = 0; y < 16; y++) {
    for (uint8_t x = 0; x < 16; x++) {
      float dx = x - 7.5f;
      float dy = y - 7.5f;
      if (dx * dx + dy * dy <= 30.0f) {
        setPixel(gImageBuf, x, y, 255, 255, 0);
      }
    }
  }
  setPixel(gImageBuf, 5, 5, 0, 0, 0); setPixel(gImageBuf, 6, 5, 0, 0, 0);
  setPixel(gImageBuf, 10, 5, 0, 0, 0); setPixel(gImageBuf, 11, 5, 0, 0, 0);
  for (uint8_t x = 5; x <= 10; x++) setPixel(gImageBuf, x, 10, 0, 0, 0);
  setPixel(gImageBuf, 4, 9, 0, 0, 0); setPixel(gImageBuf, 11, 9, 0, 0, 0);
}

void generateLike() {
  memset(gImageBuf, 0, IMAGE_SIZE);
  for (uint8_t y = 8; y <= 13; y++) for (uint8_t x = 5; x <= 10; x++) setPixel(gImageBuf, x, y, 24, 119, 242);
  for (uint8_t y = 2; y <= 7; y++) for (uint8_t x = 6; x <= 9; x++) setPixel(gImageBuf, x, y, 24, 119, 242);
}

void generateDislike() {
  memset(gImageBuf, 0, IMAGE_SIZE);
  for (uint8_t y = 3; y <= 8; y++) for (uint8_t x = 5; x <= 10; x++) setPixel(gImageBuf, x, y, 255, 0, 0);
  for (uint8_t y = 9; y <= 14; y++) for (uint8_t x = 6; x <= 9; x++) setPixel(gImageBuf, x, y, 255, 0, 0);
}

void generateMiddleFinger() {
  memset(gImageBuf, 0, IMAGE_SIZE);
  for (uint8_t y = 8; y <= 13; y++) for (uint8_t x = 5; x <= 10; x++) setPixel(gImageBuf, x, y, 255, 204, 0);
  for (uint8_t y = 2; y <= 7; y++) for (uint8_t x = 7; x <= 8; x++) setPixel(gImageBuf, x, y, 255, 204, 0);
}

void generateStar() {
  memset(gImageBuf, 0, IMAGE_SIZE);
  uint8_t r = 255, g = 215, b = 0;
  for (uint8_t y = 6; y <= 9; y++) for (uint8_t x = 6; x <= 9; x++) setPixel(gImageBuf, x, y, r, g, b);
  for (uint8_t i = 0; i < 4; i++) {
    setPixel(gImageBuf, 7, i, r, g, b); setPixel(gImageBuf, 8, i, r, g, b);
    setPixel(gImageBuf, 7, 12 + i, r, g, b); setPixel(gImageBuf, 8, 12 + i, r, g, b);
    setPixel(gImageBuf, i, 7, r, g, b); setPixel(gImageBuf, i, 8, r, g, b);
    setPixel(gImageBuf, 12 + i, 7, r, g, b); setPixel(gImageBuf, 12 + i, 8, r, g, b);
  }
}

void generateFire() {
  memset(gImageBuf, 0, IMAGE_SIZE);
  for (uint8_t y = 0; y < 16; y++) {
    for (uint8_t x = 0; x < 16; x++) {
      float dx = fabs(x - 7.5f);
      if (dx < (14.0f - y) * 0.6f && y > 2) {
        uint8_t r = 255;
        uint8_t g = (y < 8) ? 255 : 160;
        uint8_t b = (y < 5) ? 80 : 0;
        setPixel(gImageBuf, x, y, r, g, b);
      }
    }
  }
}

void generateSkull() {
  memset(gImageBuf, 0, IMAGE_SIZE);
  for (uint8_t y = 2; y <= 10; y++) {
    for (uint8_t x = 4; x <= 11; x++) {
      float dx = x - 7.5f;
      float dy = y - 6.0f;
      if (dx * dx + dy * dy <= 16.0f) {
        setPixel(gImageBuf, x, y, 255, 255, 255);
      }
    }
  }
  setPixel(gImageBuf, 5, 5, 0, 0, 0); setPixel(gImageBuf, 6, 5, 0, 0, 0);
  setPixel(gImageBuf, 9, 5, 0, 0, 0); setPixel(gImageBuf, 10, 5, 0, 0, 0);
  setPixel(gImageBuf, 7, 7, 0, 0, 0); setPixel(gImageBuf, 8, 7, 0, 0, 0);
  for (uint8_t x = 6; x <= 9; x++) setPixel(gImageBuf, x, 9, 0, 0, 0);
  setPixel(gImageBuf, 6, 10, 255, 255, 255); setPixel(gImageBuf, 9, 10, 255, 255, 255);
}

void generateCheck() {
  memset(gImageBuf, 0, IMAGE_SIZE);
  uint8_t r = 0, g = 255, b = 0;
  setPixel(gImageBuf, 3, 8, r, g, b); setPixel(gImageBuf, 4, 9, r, g, b);
  setPixel(gImageBuf, 5, 10, r, g, b); setPixel(gImageBuf, 6, 9, r, g, b);
  setPixel(gImageBuf, 7, 8, r, g, b); setPixel(gImageBuf, 8, 7, r, g, b);
  setPixel(gImageBuf, 9, 6, r, g, b); setPixel(gImageBuf, 10, 5, r, g, b);
  setPixel(gImageBuf, 11, 4, r, g, b); setPixel(gImageBuf, 12, 3, r, g, b);
}

void generateArrowUp() {
  memset(gImageBuf, 0, IMAGE_SIZE);
  uint8_t r = 255, g = 255, b = 255;
  for (uint8_t y = 6; y <= 14; y++) { setPixel(gImageBuf, 7, y, r, g, b); setPixel(gImageBuf, 8, y, r, g, b); }
  for (uint8_t y = 2; y <= 6; y++) {
    uint8_t w = 6 - y;
    for (uint8_t x = 7 - w; x <= 8 + w; x++) setPixel(gImageBuf, x, y, r, g, b);
  }
}

void initDefaultImages() {
  struct { void (*gen)(); const char* name; } defs[] = {
    { generateHeart, "heart" },
    { generateSmiley, "smiley" },
    { generateLike, "like" },
    { generateDislike, "dislike" },
    { generateMiddleFinger, "middle finger" },
    { generateStar, "star" },
    { generateFire, "fire" },
    { generateSkull, "skull" },
    { generateCheck, "check" },
    { generateArrowUp, "arrow up" },
  };
  for (uint8_t i = 0; i < 10; i++) {
    if (!hasImage(i)) {
      defs[i].gen();
      saveImage(i, gImageBuf);
      Serial.print(F("Default: slot ")); Serial.print(i);
      Serial.print(F(" = ")); Serial.println(defs[i].name);
    }
  }
}

// ---------- HTML ----------
static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>16×16 RGB Matrix Controller</title>
<style>
:root {
  --bg: #111; --fg: #eee; --panel: #1a1a1a; --accent: #0a84ff;
  --cell: #222; --grid: #333; --btn: #333; --btn-hover: #444;
  --input-bg: #222; --input-border: #555;
}
[data-theme="light"] {
  --bg: #f5f5f5; --fg: #111; --panel: #fff; --accent: #007aff;
  --cell: #ddd; --grid: #bbb; --btn: #e0e0e0; --btn-hover: #d0d0d0;
  --input-bg: #fff; --input-border: #ccc;
}
[data-theme="matrix"] {
  --bg: #000; --fg: #00ff41; --panel: #001100; --accent: #00ff41;
  --cell: #001a00; --grid: #003300; --btn: #002200; --btn-hover: #003300;
  --input-bg: #001100; --input-border: #00ff41;
}
[data-theme="win95"] {
  --bg: #c0c0c0; --fg: #000; --panel: #c0c0c0; --accent: #000080;
  --cell: #a0a0a0; --grid: #808080; --btn: #c0c0c0; --btn-hover: #d4d4d4;
  --input-bg: #fff; --input-border: #808080;
}
[data-theme="win95"] button,
[data-theme="win95"] .remote-btn,
[data-theme="win95"] .editor-cell,
[data-theme="win95"] input,
[data-theme="win95"] select {
  border-top: 2px solid #fff;
  border-left: 2px solid #fff;
  border-bottom: 2px solid #404040;
  border-right: 2px solid #404040;
  border-radius: 0 !important;
}
[data-theme="win95"] button:active,
[data-theme="win95"] .remote-btn:active {
  border-top: 2px solid #404040;
  border-left: 2px solid #404040;
  border-bottom: 2px solid #fff;
  border-right: 2px solid #fff;
}
* { box-sizing: border-box; margin: 0; padding: 0; }
body {
  font-family: -apple-system, BlinkMacSystemFont, sans-serif;
  background: var(--bg); color: var(--fg); min-height: 100vh;
  display: flex; flex-direction: column;
}
header {
  display: flex; gap: 4px; padding: 8px;
  background: var(--panel); border-bottom: 1px solid var(--grid);
  overflow-x: auto; position: sticky; top: 0; z-index: 10;
}
header button {
  background: var(--btn); color: var(--fg); border: 1px solid var(--grid);
  padding: 8px 14px; border-radius: 6px; cursor: pointer; white-space: nowrap;
  font-size: 0.9rem;
}
header button:hover { background: var(--btn-hover); }
header button.active { background: var(--accent); color: #fff; border-color: var(--accent); }
main { flex: 1; padding: 16px; max-width: 480px; margin: 0 auto; width: 100%; }
.tab { display: none; animation: fade .2s; }
.tab.active { display: block; }
@keyframes fade { from { opacity: 0; } to { opacity: 1; } }
h2 { font-size: 1.1rem; margin-bottom: 14px; text-align: center; }
.remote-grid { display: grid; grid-template-columns: repeat(4, 1fr); gap: 10px; }
.remote-btn {
  aspect-ratio: 1; background: var(--btn); border: 1px solid var(--grid);
  border-radius: 10px; display: flex; align-items: center; justify-content: center;
  font-size: 1rem; font-weight: 600; cursor: pointer; color: var(--fg);
}
.remote-btn:hover { background: var(--btn-hover); }
.remote-btn:active { transform: scale(0.92); }
.slot-row { display: flex; gap: 8px; margin-bottom: 12px; align-items: center; flex-wrap: wrap; }
.slot-row select, .slot-row button { padding: 6px 10px; border-radius: 6px; border: 1px solid var(--grid); background: var(--btn); color: var(--fg); cursor: pointer; }
.editor-grid {
  display: grid; grid-template-columns: repeat(16, 1fr); gap: 2px;
  width: 100%; max-width: 320px; margin: 0 auto 12px;
}
.editor-cell { aspect-ratio: 1; background: var(--cell); border: 1px solid var(--grid); border-radius: 2px; cursor: pointer; }
.editor-cell:hover { transform: scale(1.2); border-color: var(--accent); z-index: 2; }
.tools { display: flex; gap: 10px; justify-content: center; align-items: center; flex-wrap: wrap; margin-bottom: 12px; }
.tools input[type="color"] { width: 44px; height: 36px; border: none; background: none; cursor: pointer; }
.tools input[type="range"] { width: 100px; }
.assign-table { width: 100%; border-collapse: collapse; font-size: 0.8rem; }
.assign-table th, .assign-table td { padding: 6px 4px; border: 1px solid var(--grid); text-align: center; }
.assign-table th { background: var(--panel); }
.assign-table input {
  width: 48px; text-align: center; background: var(--input-bg); color: var(--fg);
  border: 1px solid var(--input-border); border-radius: 4px; padding: 4px;
}
.assign-btn { text-align: center; margin-top: 12px; }
.btn-save {
  background: var(--accent) !important; color: #fff !important;
  border-color: var(--accent) !important; font-weight: 600;
  padding: 10px 20px !important; border-radius: 8px !important;
  box-shadow: 0 2px 8px rgba(0,0,0,0.3);
}
.btn-save:hover { filter: brightness(1.15); }
#btnErase {
  opacity: 0.6;
  transition: all 0.2s;
}
#btnErase.active {
  background: #ff4444 !important;
  border-color: #ff4444 !important;
  color: #fff !important;
  opacity: 1;
  box-shadow: 0 0 12px rgba(255, 68, 68, 0.6);
}
.settings-row { display: flex; justify-content: space-between; align-items: center; padding: 14px 0; border-bottom: 1px solid var(--grid); }
.settings-row select { padding: 6px; background: var(--input-bg); color: var(--fg); border: 1px solid var(--input-border); border-radius: 4px; }
.info { text-align: center; font-size: 0.7rem; color: #888; margin-top: 20px; padding-bottom: 20px; }
.tpl-grid { display: grid; grid-template-columns: repeat(6, 1fr); gap: 6px; max-width: 320px; margin: 0 auto; }
.tpl-btn { aspect-ratio: 1; background: var(--cell); border: 1px solid var(--grid); border-radius: 4px; cursor: pointer; overflow: hidden; padding: 0; }
.tpl-btn canvas { width: 100%; height: 100%; image-rendering: pixelated; display: block; }
.remote-btn { position: relative; overflow: hidden; padding: 0; }
.remote-btn canvas { width: 100%; height: 100%; image-rendering: pixelated; position: absolute; top: 0; left: 0; }
.rnum { position: relative; z-index: 1; font-size: 0.75rem; font-weight: 700; text-shadow: 0 1px 2px #000, 0 0 4px #000; pointer-events: none; color: #fff; }
</style>
</head>
<body data-theme="dark">

<header id="tabs">
  <button onclick="showTab('remote',this)" class="active" data-t="remote">Remote</button>
  <button onclick="showTab('library',this)" data-t="library">Library</button>
  <button onclick="showTab('assign',this)" data-t="assign">Assign</button>
  <button onclick="showTab('effects',this)" data-t="effects">Effects</button>
  <button onclick="showTab('settings',this)" data-t="settings">Settings</button>
  <button onclick="showTab('help',this)" data-t="help">Help</button>
</header>

<main>
  <div id="tab-remote" class="tab active">
    <h2 data-t="remoteTitle">Virtual Buttons</h2>
    <div class="remote-grid" id="remoteGrid"></div>
  </div>

  <div id="tab-library" class="tab">
    <h2 data-t="libraryTitle">Image Library</h2>
    <div class="slot-row">
      <label data-t="slot">Slot:</label>
      <select id="libSlot" onchange="loadLibSlot()"></select>
      <button onclick="saveLibSlot()" class="btn-save" data-t="save">Save</button>
      <button onclick="clearLibSlot()" data-t="clear">Clear</button>
    </div>
    <div class="editor-grid" id="libGrid"></div>
    <div class="tools">
      <label data-t="color">Color:</label>
      <input type="color" id="libColor" value="#ff0000">
      <button id="btnErase" onclick="toggleErase()" data-t="erase">Eraser</button>
      <label data-t="brightness">Brightness:</label>
      <input type="range" id="briRange" min="0" max="255" value="64" oninput="setBri(this.value)">
      <span id="briVal">64</span>
    </div>
    <div style="margin-top:12px;">
      <label data-t="templates" style="display:block; margin-bottom:6px; font-weight:600;">Templates:</label>
      <div class="tpl-grid" id="tplGrid"></div>
    </div>
  </div>

  <div id="tab-assign" class="tab">
    <h2 data-t="assignTitle">Button Mapping</h2>
    <table class="assign-table">
      <thead><tr><th data-t="btn">Btn</th><th data-t="pin">Pin</th><th data-t="image">Image</th></tr></thead>
      <tbody id="assignBody"></tbody>
    </table>
    <div class="assign-btn"><button onclick="saveAssign()" class="btn-save" data-t="apply">Apply</button></div>
  </div>

  <div id="tab-effects" class="tab">
    <h2 data-t="effectsTitle">Effects</h2>
    <div class="settings-row">
      <label data-t="fadeIn">Fade In (ms):</label>
      <input type="number" id="effFadeIn" value="0" min="0" max="5000" style="width:80px; text-align:center; background:var(--input-bg); color:var(--fg); border:1px solid var(--input-border); border-radius:4px; padding:4px;">
    </div>
    <div class="settings-row">
      <label data-t="fadeOut">Fade Out (ms):</label>
      <input type="number" id="effFadeOut" value="0" min="0" max="5000" style="width:80px; text-align:center; background:var(--input-bg); color:var(--fg); border:1px solid var(--input-border); border-radius:4px; padding:4px;">
    </div>
    <div class="settings-row">
      <label data-t="pause">Pause (ms):</label>
      <input type="number" id="effPause" value="0" min="0" max="10000" style="width:80px; text-align:center; background:var(--input-bg); color:var(--fg); border:1px solid var(--input-border); border-radius:4px; padding:4px;">
    </div>
    <div class="settings-row">
      <label data-t="cycles">Cycles:</label>
      <input type="number" id="effCycles" value="1" min="1" max="255" style="width:80px; text-align:center; background:var(--input-bg); color:var(--fg); border:1px solid var(--input-border); border-radius:4px; padding:4px;">
    </div>
    <div class="settings-row">
      <label data-t="maxDuration">Show Time (ms):</label>
      <input type="number" id="effMaxDur" value="1000" min="0" max="30000" style="width:80px; text-align:center; background:var(--input-bg); color:var(--fg); border:1px solid var(--input-border); border-radius:4px; padding:4px;">
    </div>
    <div class="assign-btn"><button onclick="saveEffects()" class="btn-save" data-t="apply">Apply</button></div>
  </div>

  <div id="tab-settings" class="tab">
    <h2 data-t="settingsTitle">Settings</h2>
    <div class="settings-row">
      <label data-t="theme">Theme:</label>
      <select id="setTheme" onchange="applyTheme()">
        <option value="dark">Dark</option>
        <option value="light">Light</option>
        <option value="matrix">Matrix</option>
        <option value="win95">Win95</option>
      </select>
    </div>
    <div class="settings-row">
      <label data-t="language">Language:</label>
      <select id="setLang" onchange="applyLang()"><option value="en">English</option><option value="ua">Українська</option></select>
    </div>
    <div class="assign-btn"><button onclick="saveSettings()" class="btn-save" data-t="apply">Apply</button></div>
  </div>

  <div id="tab-help" class="tab">
    <h2 data-t="helpTitle">Help</h2>
    <p style="text-align:center; color:#888; margin-top:40px;" data-t="helpSoon">Coming soon...</p>
  </div>
</main>
<div class="info">SSID: ESP32-RGB-AP • IP: 192.168.4.1</div>

<script>
const T = {
  en: { remote:"Remote", library:"Library", assign:"Assign", effects:"Effects", settings:"Settings", help:"Help",
        remoteTitle:"Virtual Buttons", libraryTitle:"Image Library", assignTitle:"Button Mapping", effectsTitle:"Effects", settingsTitle:"Settings", helpTitle:"Help",
        slot:"Slot", save:"Save", load:"Load", clear:"Clear", color:"Color", erase:"Eraser", brightness:"Brightness",
        btn:"Btn", pin:"Pin", image:"Image", apply:"Apply", theme:"Theme", language:"Language", helpSoon:"Coming soon...",
        templates:"Templates", fadeIn:"Fade In", fadeOut:"Fade Out", pause:"Pause", cycles:"Cycles", maxDuration:"Show Time" },
  ua: { remote:"Пульт", library:"Бібліотека", assign:"Назначення", effects:"Ефекти", settings:"Налаштування", help:"Довідка",
        remoteTitle:"Віртуальні кнопки", libraryTitle:"Бібліотека", assignTitle:"Назначення", effectsTitle:"Ефекти", settingsTitle:"Налаштування", helpTitle:"Довідка",
        slot:"Слот", save:"Зберегти", load:"Завантажити", clear:"Очистити", color:"Колір", erase:"Гумка", brightness:"Яскравість",
        btn:"Кнопка", pin:"Пін", image:"Зображення", apply:"Застосувати", theme:"Тема", language:"Мова", helpSoon:"Незабаром...",
        templates:"Шаблони", fadeIn:"Затухання вхід", fadeOut:"Затухання вихід", pause:"Пауза", cycles:"Цикли", maxDuration:"Час показу" }
};

let isErasing = false, isDrawing = false;
let libData = new Uint8Array(768);
let currentSlot = 0;

function applyLang() {
  const l = document.getElementById('setLang').value;
  document.querySelectorAll('[data-t]').forEach(el => {
    const k = el.dataset.t;
    if (T[l][k]) el.textContent = T[l][k];
  });
}
function applyTheme() {
  document.body.dataset.theme = document.getElementById('setTheme').value;
}
function showTab(name, btn) {
  document.querySelectorAll('.tab').forEach(t => t.classList.remove('active'));
  document.getElementById('tab-' + name).classList.add('active');
  document.querySelectorAll('#tabs button').forEach(b => b.classList.remove('active'));
  if (btn) btn.classList.add('active');
}

function initRemote() {
  const g = document.getElementById('remoteGrid');
  for (let i = 0; i < 20; i++) {
    const b = document.createElement('button');
    b.className = 'remote-btn';
    b.id = 'rbtn' + i;
    b.innerHTML = `<canvas width="16" height="16" id="rcvs${i}"></canvas><span class="rnum">${i+1}</span>`;
    b.onclick = () => fetch('/api/button/press?id=' + i);
    g.appendChild(b);
  }
}
function drawRemoteThumb(idx, b64) {
  const dec = atob(b64);
  const cvs = document.getElementById('rcvs' + idx);
  if (!cvs) return;
  const ctx = cvs.getContext('2d');
  const img = ctx.createImageData(16, 16);
  for (let i = 0; i < 256; i++) {
    img.data[i*4] = dec.charCodeAt(i*3);
    img.data[i*4+1] = dec.charCodeAt(i*3+1);
    img.data[i*4+2] = dec.charCodeAt(i*3+2);
    img.data[i*4+3] = 255;
  }
  ctx.putImageData(img, 0, 0);
}
function loadRemoteThumbs() {
  fetch('/api/button/list').then(r => r.json()).then(cfg => {
    for (let i = 0; i < 20; i++) {
      if (cfg.buttons[i].imageId !== 255) {
        fetch('/api/image/get?id=' + cfg.buttons[i].imageId)
          .then(r => r.json())
          .then(j => { if (j.data) drawRemoteThumb(i, j.data); })
          .catch(()=>{});
      }
    }
  });
}

function initLibGrid() {
  const g = document.getElementById('libGrid');
  for (let y = 0; y < 16; y++) {
    for (let x = 0; x < 16; x++) {
      const d = document.createElement('div');
      d.className = 'editor-cell';
      d.dataset.x = x; d.dataset.y = y;
      d.addEventListener('mousedown', e => { isDrawing = true; paint(x, y, e); });
      d.addEventListener('mouseenter', e => { if (isDrawing) paint(x, y, e); });
      d.addEventListener('mouseup', () => { isDrawing = false; });
      g.appendChild(d);
    }
  }
  document.body.addEventListener('mouseup', () => { isDrawing = false; });
}
function paint(x, y, e) {
  let r, g, b, color;
  if (isErasing || (e && e.shiftKey)) { r = g = b = 0; color = 'var(--cell)'; }
  else {
    const c = document.getElementById('libColor').value;
    r = parseInt(c.substr(1,2),16); g = parseInt(c.substr(3,2),16); b = parseInt(c.substr(5,2),16);
    color = c;
  }
  const idx = (y * 16 + x) * 3;
  libData[idx] = r; libData[idx+1] = g; libData[idx+2] = b;
  document.querySelector(`.editor-cell[data-x="${x}"][data-y="${y}"]`).style.background = color;
  fetch(`/api/pixel?x=${x}&y=${y}&r=${r}&g=${g}&b=${b}`);
}
function toggleErase() {
  isErasing = !isErasing;
  document.getElementById('btnErase').classList.toggle('active', isErasing);
}
function setBri(v) {
  document.getElementById('briVal').textContent = v;
  fetch('/api/brightness?val=' + v);
}
function clearLibSlot() {
  libData.fill(0);
  document.querySelectorAll('.editor-cell').forEach(c => c.style.background = 'var(--cell)');
  fetch('/api/clear');
}
function saveLibSlot() {
  const s = String.fromCharCode.apply(null, libData);
  fetch('/api/image/save?id=' + currentSlot, {
    method: 'POST', headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ data: btoa(s) })
  }).then(() => alert('Saved'));
}
function loadLibSlot() {
  currentSlot = parseInt(document.getElementById('libSlot').value);
  fetch('/api/image/get?id=' + currentSlot).then(r => r.json()).then(j => {
    if (j.data) {
      const dec = atob(j.data);
      for (let i = 0; i < 768; i++) libData[i] = dec.charCodeAt(i);
    } else { libData.fill(0); }
    drawLibGrid();
  }).catch(() => { libData.fill(0); drawLibGrid(); });
}
function drawLibGrid() {
  document.querySelectorAll('.editor-cell').forEach(d => {
    const x = +d.dataset.x, y = +d.dataset.y, idx = (y * 16 + x) * 3;
    d.style.background = `rgb(${libData[idx]},${libData[idx+1]},${libData[idx+2]})`;
  });
}

function initAssign() {
  const tb = document.getElementById('assignBody');
  let pinOpts = '<option value="255">—</option>';
  for (let p = 0; p <= 48; p++) pinOpts += `<option value="${p}">${p}</option>`;
  let slotOpts = '<option value="255">—</option>';
  for (let s = 1; s <= 20; s++) slotOpts += `<option value="${s}">${s}</option>`;
  fetch('/api/button/list').then(r => r.json()).then(cfg => {
    for (let i = 0; i < 20; i++) {
      const tr = document.createElement('tr');
      const pinSel = cfg.buttons[i].pin === 255 ? '255' : String(cfg.buttons[i].pin);
      const imgSel = cfg.buttons[i].imageId === 255 ? '255' : String(cfg.buttons[i].imageId + 1);
      tr.innerHTML = `<td>${i+1}</td><td><select id="apin${i}">${pinOpts}</select></td><td><select id="aimg${i}">${slotOpts}</select></td>`;
      tb.appendChild(tr);
      document.getElementById('apin'+i).value = pinSel;
      document.getElementById('aimg'+i).value = imgSel;
    }
  });
}
function saveAssign() {
  const btns = [];
  for (let i = 0; i < 20; i++) {
    const pinVal = document.getElementById('apin'+i).value;
    const imgVal = document.getElementById('aimg'+i).value;
    btns.push({ pin: parseInt(pinVal), imageId: imgVal === '255' ? 255 : (parseInt(imgVal) - 1) });
  }
  fetch('/api/button/set', {
    method: 'POST', headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ buttons: btns })
  }).then(() => alert('Applied'));
}

const THEME_MAP = { dark: 0, light: 1, matrix: 2, win95: 3 };
const THEME_REV = ['dark', 'light', 'matrix', 'win95'];

function loadSettings() {
  fetch('/api/ui/get').then(r => r.json()).then(cfg => {
    document.getElementById('setLang').value = cfg.language === 1 ? 'ua' : 'en';
    document.getElementById('setTheme').value = THEME_REV[cfg.theme] || 'dark';
    applyLang(); applyTheme();
  });
}
function saveSettings() {
  const cfg = {
    language: document.getElementById('setLang').value === 'ua' ? 1 : 0,
    theme: THEME_MAP[document.getElementById('setTheme').value] || 0
  };
  fetch('/api/ui/set', {
    method: 'POST', headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(cfg)
  }).then(() => alert('Saved'));
}

function tplBuf() { return new Uint8Array(768); }
function setTpl(buf, x, y, r, g, b) {
  if (x < 0 || x > 15 || y < 0 || y > 15) return;
  const i = (y * 16 + x) * 3;
  buf[i] = r; buf[i+1] = g; buf[i+2] = b;
}
function genArrowUp(col) {
  const b = tplBuf(), [r,g,bl] = col;
  for (let y = 0; y < 16; y++) for (let x = 0; x < 16; x++) {
    let d = false;
    if (y < 8) { let w = y; if (x >= 7-w && x <= 8+w) d = true; }
    else if (x >= 6 && x <= 9) d = true;
    if (d) setTpl(b, x, y, r, g, bl);
  }
  return b;
}
function genArrowDown(col) {
  const b = tplBuf(), [r,g,bl] = col;
  for (let y = 0; y < 16; y++) for (let x = 0; x < 16; x++) {
    let d = false;
    if (y >= 8) { let w = 15-y; if (x >= 7-w && x <= 8+w) d = true; }
    else if (x >= 6 && x <= 9) d = true;
    if (d) setTpl(b, x, y, r, g, bl);
  }
  return b;
}
function genArrowLeft(col) {
  const b = tplBuf(), [r,g,bl] = col;
  for (let y = 0; y < 16; y++) for (let x = 0; x < 16; x++) {
    let d = false;
    if (x < 8) { let w = x; if (y >= 7-w && y <= 8+w) d = true; }
    else if (y >= 6 && y <= 9) d = true;
    if (d) setTpl(b, x, y, r, g, bl);
  }
  return b;
}
function genArrowRight(col) {
  const b = tplBuf(), [r,g,bl] = col;
  for (let y = 0; y < 16; y++) for (let x = 0; x < 16; x++) {
    let d = false;
    if (x >= 8) { let w = 15-x; if (y >= 7-w && y <= 8+w) d = true; }
    else if (y >= 6 && y <= 9) d = true;
    if (d) setTpl(b, x, y, r, g, bl);
  }
  return b;
}
function genCross(col) {
  const b = tplBuf(), [r,g,bl] = col;
  for (let i = 0; i < 16; i++) { setTpl(b, i, i, r, g, bl); setTpl(b, i, 15-i, r, g, bl); }
  return b;
}
function genCircle(col) {
  const b = tplBuf(), [r,g,bl] = col;
  for (let y = 0; y < 16; y++) for (let x = 0; x < 16; x++) {
    const dx = x-7.5, dy = y-7.5;
    if (Math.abs(Math.sqrt(dx*dx+dy*dy)-6.5) < 1.0) setTpl(b, x, y, r, g, bl);
  }
  return b;
}
function genSquare(col) {
  const b = tplBuf(), [r,g,bl] = col;
  for (let x = 3; x <= 12; x++) { setTpl(b, x, 3, r,g,bl); setTpl(b, x, 12, r,g,bl); }
  for (let y = 3; y <= 12; y++) { setTpl(b, 3, y, r,g,bl); setTpl(b, 12, y, r,g,bl); }
  return b;
}
function genHeart(col) {
  const b = tplBuf(), [r,g,bl] = col;
  const h = ['..............','..............','...##....##...','..####..####..','.##########...','.#########....','..#######.....','...#####......','....###.......','.....#........','..............','..............','..............','..............','..............','..............'];
  for (let y = 0; y < 16; y++) for (let x = 0; x < 16; x++) if (h[y] && h[y][x] === '#') setTpl(b, x, y, r, g, bl);
  return b;
}
function genStar(col) {
  const b = tplBuf(), [r,g,bl] = col;
  const h = ['..............','.......#......','.......#......','...#...#...#..','....#..#..#...','.....#####....','......###.....','.....#####....','....#..#..#...','...#...#...#..','.......#......','.......#......','..............','..............','..............','..............'];
  for (let y = 0; y < 16; y++) for (let x = 0; x < 16; x++) if (h[y] && h[y][x] === '#') setTpl(b, x, y, r, g, bl);
  return b;
}
function genSmiley(col) {
  const b = tplBuf(), [r,g,bl] = col;
  for (let y = 0; y < 16; y++) for (let x = 0; x < 16; x++) {
    const dx = x-7.5, dy = y-7.5, d = Math.sqrt(dx*dx+dy*dy);
    if (Math.abs(d-6.5) < 1.0) setTpl(b, x, y, r, g, bl);
    if (d < 6.5) {
      if (y === 5 && (x === 5 || x === 10)) setTpl(b, x, y, r, g, bl);
      if (y >= 9 && y <= 11 && x >= 5 && x <= 10) {
        const mx = (x-7.5)/3.0, my = (y-9)/2.0;
        if (mx*mx + my*my <= 1.2) setTpl(b, x, y, r, g, bl);
      }
    }
  }
  return b;
}
function genCheck(col) {
  const b = tplBuf(), [r,g,bl] = col;
  const pts = [[2,8],[3,9],[4,10],[5,11],[6,10],[7,9],[8,8],[9,7],[10,6],[11,5],[12,4],[13,3]];
  for (const [x,y] of pts) {
    setTpl(b, x, y, r, g, bl); setTpl(b, x+1, y, r, g, bl);
    setTpl(b, x, y+1, r, g, bl); setTpl(b, x+1, y+1, r, g, bl);
  }
  return b;
}
function genDiamond(col) {
  const b = tplBuf(), [r,g,bl] = col;
  for (let y = 0; y < 16; y++) for (let x = 0; x < 16; x++) {
    let d = false, w = y < 8 ? y : 15-y;
    if (x >= 7-w && x <= 8+w) d = true;
    if (d) setTpl(b, x, y, r, g, bl);
  }
  return b;
}
const TEMPLATES = [
  { name:'↑', gen:()=>genArrowUp([0,200,255]) },
  { name:'↓', gen:()=>genArrowDown([0,200,255]) },
  { name:'←', gen:()=>genArrowLeft([0,200,255]) },
  { name:'→', gen:()=>genArrowRight([0,200,255]) },
  { name:'✕', gen:()=>genCross([255,50,50]) },
  { name:'○', gen:()=>genCircle([255,200,0]) },
  { name:'□', gen:()=>genSquare([255,200,0]) },
  { name:'♥', gen:()=>genHeart([255,0,80]) },
  { name:'★', gen:()=>genStar([255,220,0]) },
  { name:'☺', gen:()=>genSmiley([0,220,0]) },
  { name:'✓', gen:()=>genCheck([0,220,100]) },
  { name:'◆', gen:()=>genDiamond([200,0,255]) }
];
function drawTplThumb(canvas, buf) {
  const ctx = canvas.getContext('2d');
  const img = ctx.createImageData(16, 16);
  for (let i = 0; i < 256; i++) {
    img.data[i*4] = buf[i*3]; img.data[i*4+1] = buf[i*3+1];
    img.data[i*4+2] = buf[i*3+2]; img.data[i*4+3] = 255;
  }
  ctx.putImageData(img, 0, 0);
}
function loadTemplates() {
  const g = document.getElementById('tplGrid');
  TEMPLATES.forEach(tpl => {
    const btn = document.createElement('button');
    btn.className = 'tpl-btn'; btn.title = tpl.name;
    const cvs = document.createElement('canvas');
    cvs.width = 16; cvs.height = 16;
    drawTplThumb(cvs, tpl.gen());
    btn.appendChild(cvs);
    btn.onclick = () => { libData.set(tpl.gen()); drawLibGrid(); };
    g.appendChild(btn);
  });
}
function loadEffects() {
  fetch('/api/effect/get').then(r => r.json()).then(cfg => {
    document.getElementById('effFadeIn').value = cfg.fadeInMs || 0;
    document.getElementById('effFadeOut').value = cfg.fadeOutMs || 0;
    document.getElementById('effPause').value = cfg.pauseMs || 0;
    document.getElementById('effCycles').value = cfg.cycles || 1;
    document.getElementById('effMaxDur').value = cfg.maxDurationMs || 1000;
  });
}
function saveEffects() {
  const cfg = {
    fadeInMs: parseInt(document.getElementById('effFadeIn').value) || 0,
    fadeOutMs: parseInt(document.getElementById('effFadeOut').value) || 0,
    pauseMs: parseInt(document.getElementById('effPause').value) || 0,
    cycles: parseInt(document.getElementById('effCycles').value) || 1,
    maxDurationMs: parseInt(document.getElementById('effMaxDur').value) || 1000
  };
  fetch('/api/effect/set', {
    method: 'POST', headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(cfg)
  }).then(() => alert('Saved'));
}
function initSlots() {
  const sel = document.getElementById('libSlot');
  for (let i = 0; i < 20; i++) {
    const opt = document.createElement('option');
    opt.value = i;
    opt.textContent = 'Slot ' + (i + 1);
    sel.appendChild(opt);
  }
}
window.onload = () => {
  initSlots();
  initRemote();
  initLibGrid();
  loadTemplates();
  initAssign();
  loadSettings();
  loadEffects();
  loadRemoteThumbs();
};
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

// ---------- Base64 ----------
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

String b64enc(const uint8_t* data, size_t len) {
  String out;
  out.reserve(((len + 2) / 3) * 4);
  for (size_t i = 0; i < len; i += 3) {
    uint32_t buf = data[i] << 16;
    if (i + 1 < len) buf |= data[i+1] << 8;
    if (i + 2 < len) buf |= data[i+2];
    out += B64[(buf >> 18) & 0x3F];
    out += B64[(buf >> 12) & 0x3F];
    out += (i + 1 < len) ? B64[(buf >> 6) & 0x3F] : '=';
    out += (i + 2 < len) ? B64[buf & 0x3F] : '=';
  }
  return out;
}

size_t b64dec(const char* in, uint8_t* out, size_t outLen) {
  int buf = 0, bits = 0;
  size_t j = 0;
  for (size_t i = 0; in[i]; i++) {
    char c = in[i];
    int v = -1;
    if (c >= 'A' && c <= 'Z') v = c - 'A';
    else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
    else if (c >= '0' && c <= '9') v = c - '0' + 52;
    else if (c == '+') v = 62;
    else if (c == '/') v = 63;
    else if (c == '=') break;
    if (v < 0) continue;
    buf = (buf << 6) | v; bits += 6;
    if (bits >= 8) {
      if (j >= outLen) break;
      out[j++] = (buf >> (bits - 8)) & 0xFF;
      bits -= 8;
    }
  }
  return j;
}

// ---------- New API handlers ----------
void handleButtonPress() {
  int id = server.arg("id").toInt();
  if (id < 0 || id >= BUTTON_COUNT) { server.send(400, "text/plain", "bad id"); return; }
  ButtonConfig& cfg = gConfig.buttons[id];
  if (cfg.imageId == 255 || cfg.imageId >= IMAGE_SLOTS || !hasImage(cfg.imageId)) {
    server.send(200, "text/plain", "not assigned");
    return;
  }
  loadImage(cfg.imageId, gEffBuf);
  gEffCycle = 0;
  gEffState = EFF_FADE_IN;
  gEffTimer = millis();
  server.send(200, "text/plain", "OK");
}

void handleImageGet() {
  int id = server.arg("id").toInt();
  if (id < 0 || id >= IMAGE_SLOTS) { server.send(400, "application/json", "{\"error\":\"bad id\"}"); return; }
  uint8_t buf[IMAGE_SIZE];
  if (!loadImage(id, buf)) { server.send(404, "application/json", "{\"error\":\"no image\"}"); return; }
  JsonDocument doc;
  doc["id"] = id;
  doc["data"] = b64enc(buf, IMAGE_SIZE);
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void handleImageSave() {
  int id = server.arg("id").toInt();
  if (id < 0 || id >= IMAGE_SLOTS) { server.send(400, "application/json", "{\"error\":\"bad id\"}"); return; }
  String body = server.arg("plain");
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) { server.send(400, "application/json", "{\"error\":\"bad json\"}"); return; }
  const char* b64 = doc["data"];
  if (!b64) { server.send(400, "application/json", "{\"error\":\"missing data\"}"); return; }
  uint8_t buf[IMAGE_SIZE];
  if (b64dec(b64, buf, IMAGE_SIZE) != IMAGE_SIZE) { server.send(400, "application/json", "{\"error\":\"bad size\"}"); return; }
  if (saveImage(id, buf)) server.send(200, "application/json", "{\"ok\":true}");
  else server.send(500, "application/json", "{\"error\":\"save failed\"}");
}

void handleImageList() {
  JsonDocument doc;
  JsonArray arr = doc["images"].to<JsonArray>();
  for (uint8_t i = 0; i < IMAGE_SLOTS; i++) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = i;
    o["has"] = hasImage(i);
  }
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void handleButtonList() {
  JsonDocument doc;
  JsonArray arr = doc["buttons"].to<JsonArray>();
  for (uint8_t i = 0; i < BUTTON_COUNT; i++) {
    JsonObject o = arr.add<JsonObject>();
    o["pin"] = gConfig.buttons[i].pin;
    o["imageId"] = gConfig.buttons[i].imageId;
  }
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void handleButtonSet() {
  String body = server.arg("plain");
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) { server.send(400, "application/json", "{\"error\":\"bad json\"}"); return; }
  JsonArray arr = doc["buttons"];
  if (!arr) { server.send(400, "application/json", "{\"error\":\"missing buttons\"}"); return; }
  for (uint8_t i = 0; i < BUTTON_COUNT && i < arr.size(); i++) {
    JsonObject o = arr[i];
    gConfig.buttons[i].pin = o["pin"] | 255;
    gConfig.buttons[i].imageId = o["imageId"] | 255;
  }
  saveConfig();
  server.send(200, "application/json", "{\"ok\":true}");
}

void handleUIGet() {
  JsonDocument doc;
  doc["language"] = gConfig.ui.language;
  doc["theme"] = gConfig.ui.theme;
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void handleUISet() {
  String body = server.arg("plain");
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) { server.send(400, "application/json", "{\"error\":\"bad json\"}"); return; }
  gConfig.ui.language = doc["language"] | 0;
  gConfig.ui.theme = doc["theme"] | 0;
  saveConfig();
  server.send(200, "application/json", "{\"ok\":true}");
}

// ---------- Effect engine ----------
static void renderEffectBuf() {
  for (uint8_t y = 0; y < MATRIX_HEIGHT; y++) {
    for (uint8_t x = 0; x < MATRIX_WIDTH; x++) {
      uint16_t idx = (y * MATRIX_WIDTH + x) * 3;
      strip.setPixelColor(XY(x, y), strip.Color(gEffBuf[idx], gEffBuf[idx+1], gEffBuf[idx+2]));
    }
  }
  strip.show();
}

static void updateEffect() {
  if (gEffState == EFF_IDLE) return;
  unsigned long now = millis();
  EffectConfig& e = gConfig.effects;
  switch (gEffState) {
    case EFF_FADE_IN: {
      if (e.fadeInMs == 0) {
        strip.setBrightness(gBrightness);
        renderEffectBuf();
        gEffTimer = now;
        gEffState = EFF_SHOW;
      } else {
        unsigned long dt = now - gEffTimer;
        if (dt >= e.fadeInMs) {
          strip.setBrightness(gBrightness);
          renderEffectBuf();
          gEffTimer = now;
          gEffState = EFF_SHOW;
        } else {
          uint8_t bri = (uint8_t)((uint32_t)dt * gBrightness / e.fadeInMs);
          strip.setBrightness(bri);
          renderEffectBuf();
        }
      }
      break;
    }
    case EFF_SHOW: {
      unsigned long showTime = e.maxDurationMs > 0 ? e.maxDurationMs : 1000;
      if (now - gEffTimer >= showTime) {
        gEffTimer = now;
        gEffState = EFF_FADE_OUT;
      }
      break;
    }
    case EFF_FADE_OUT: {
      if (e.fadeOutMs == 0) {
        strip.clear();
        strip.show();
        gEffTimer = now;
        gEffState = EFF_PAUSE;
      } else {
        unsigned long dt = now - gEffTimer;
        if (dt >= e.fadeOutMs) {
          strip.clear();
          strip.show();
          gEffTimer = now;
          gEffState = EFF_PAUSE;
        } else {
          uint8_t bri = gBrightness - (uint8_t)((uint32_t)dt * gBrightness / e.fadeOutMs);
          strip.setBrightness(bri);
          renderEffectBuf();
        }
      }
      break;
    }
    case EFF_PAUSE: {
      if (now - gEffTimer >= e.pauseMs) {
        gEffCycle++;
        if (gEffCycle >= e.cycles || e.cycles == 0) {
          gEffState = EFF_IDLE;
          strip.setBrightness(gBrightness);
        } else {
          gEffTimer = now;
          gEffState = EFF_FADE_IN;
        }
      }
      break;
    }
    default: break;
  }
}

void handleEffectGet() {
  JsonDocument doc;
  doc["fadeInMs"] = gConfig.effects.fadeInMs;
  doc["fadeOutMs"] = gConfig.effects.fadeOutMs;
  doc["pauseMs"] = gConfig.effects.pauseMs;
  doc["cycles"] = gConfig.effects.cycles;
  doc["maxDurationMs"] = gConfig.effects.maxDurationMs;
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void handleEffectSet() {
  String body = server.arg("plain");
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) { server.send(400, "application/json", "{\"error\":\"bad json\"}"); return; }
  gConfig.effects.fadeInMs = doc["fadeInMs"] | 0;
  gConfig.effects.fadeOutMs = doc["fadeOutMs"] | 0;
  gConfig.effects.pauseMs = doc["pauseMs"] | 0;
  gConfig.effects.cycles = doc["cycles"] | 1;
  gConfig.effects.maxDurationMs = doc["maxDurationMs"] | 1000;
  saveConfig();
  server.send(200, "application/json", "{\"ok\":true}");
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
  server.on("/api/button/press", HTTP_GET, handleButtonPress);
  server.on("/api/image/get", HTTP_GET, handleImageGet);
  server.on("/api/image/save", HTTP_POST, handleImageSave);
  server.on("/api/image/list", HTTP_GET, handleImageList);
  server.on("/api/button/list", HTTP_GET, handleButtonList);
  server.on("/api/button/set", HTTP_POST, handleButtonSet);
  server.on("/api/ui/get", HTTP_GET, handleUIGet);
  server.on("/api/ui/set", HTTP_POST, handleUISet);
  server.on("/api/effect/get", HTTP_GET, handleEffectGet);
  server.on("/api/effect/set", HTTP_POST, handleEffectSet);
  server.begin();

  Serial.println(F("Web server started. Open http://192.168.4.1"));
}

void loop() {
  server.handleClient();
  updateEffect();
}
