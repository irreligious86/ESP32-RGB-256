#include "Storage.h"

Storage::Storage() : _cfgLoaded(false) {}

bool Storage::begin() {
  if (!SPIFFS.begin(true)) {
    Serial.println(F("SPIFFS init failed"));
    return false;
  }
  loadConfig();
  return true;
}

void Storage::end() {
  SPIFFS.end();
}

const char* Storage::imagePath(uint8_t slot) {
  snprintf(_keyBuf, sizeof(_keyBuf), "/img_%02u.bin", slot);
  return _keyBuf;
}

bool Storage::loadConfig() {
  _cfgLoaded = false;
  File f = SPIFFS.open("/config.bin", "r");
  if (!f) return false;
  size_t len = f.read((uint8_t*)&_cfg, sizeof(DeviceConfig));
  f.close();
  if (len != sizeof(DeviceConfig) || _cfg.magic != CONFIG_MAGIC) return false;
  _cfgLoaded = true;
  return true;
}

bool Storage::saveConfig() {
  File f = SPIFFS.open("/config.bin", "w");
  if (!f) return false;
  size_t len = f.write((const uint8_t*)&_cfg, sizeof(DeviceConfig));
  f.close();
  return len == sizeof(DeviceConfig);
}

bool Storage::initDefaults() {
  if (_cfgLoaded) return true;

  Serial.println(F("Storage: initializing defaults"));
  memset(&_cfg, 0, sizeof(DeviceConfig));

  for (uint8_t i = 0; i < BUTTON_COUNT; i++) {
    _cfg.buttons[i].pin = 255;
    _cfg.buttons[i].imageId = 255;
  }

  _cfg.effect.riseSpeed = 15;
  _cfg.effect.fallSpeed = 10;
  _cfg.effect.pauseMs = 300;
  _cfg.effect.cycles = 3;
  _cfg.effect.maxDuration = 60;

  _cfg.ui.language = 0;
  _cfg.ui.theme = 0;
  _cfg.magic = CONFIG_MAGIC;

  _cfgLoaded = saveConfig();
  return _cfgLoaded;
}

// ---------- Images ----------
bool Storage::getImage(uint8_t slot, uint8_t* buf) {
  if (slot >= IMAGE_SLOTS || !buf) return false;
  File f = SPIFFS.open(imagePath(slot), "r");
  if (!f) return false;
  size_t len = f.read(buf, IMAGE_SIZE);
  f.close();
  return len == IMAGE_SIZE;
}

bool Storage::setImage(uint8_t slot, const uint8_t* buf) {
  if (slot >= IMAGE_SLOTS || !buf) return false;
  File f = SPIFFS.open(imagePath(slot), "w");
  if (!f) return false;
  size_t len = f.write(buf, IMAGE_SIZE);
  f.close();
  return len == IMAGE_SIZE;
}

bool Storage::hasImage(uint8_t slot) {
  if (slot >= IMAGE_SLOTS) return false;
  return SPIFFS.exists(imagePath(slot));
}

bool Storage::clearImage(uint8_t slot) {
  if (slot >= IMAGE_SLOTS) return false;
  return SPIFFS.remove(imagePath(slot));
}

// ---------- Buttons ----------
bool Storage::getButton(uint8_t idx, ButtonConfig& cfg) {
  if (idx >= BUTTON_COUNT || !_cfgLoaded) return false;
  cfg = _cfg.buttons[idx];
  return true;
}

bool Storage::setButton(uint8_t idx, const ButtonConfig& cfg) {
  if (idx >= BUTTON_COUNT || !_cfgLoaded) return false;
  _cfg.buttons[idx] = cfg;
  return saveConfig();
}

// ---------- Effect ----------
bool Storage::getEffect(EffectConfig& cfg) {
  if (!_cfgLoaded) return false;
  cfg = _cfg.effect;
  return true;
}

bool Storage::setEffect(const EffectConfig& cfg) {
  if (!_cfgLoaded) return false;
  _cfg.effect = cfg;
  return saveConfig();
}

// ---------- UI ----------
bool Storage::getUI(UIConfig& cfg) {
  if (!_cfgLoaded) return false;
  cfg = _cfg.ui;
  return true;
}

bool Storage::setUI(const UIConfig& cfg) {
  if (!_cfgLoaded) return false;
  _cfg.ui = cfg;
  return saveConfig();
}
