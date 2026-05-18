#include "Buttons.h"

Buttons::Buttons(Storage& storage) : _storage(storage) {}

void Buttons::begin() {
  for (uint8_t i = 0; i < BUTTON_COUNT; i++) {
    ButtonConfig cfg;
    _storage.getButton(i, cfg);
    _pins[i] = cfg.pin;
    _lastChange[i] = 0;
    _state[i] = false;
    if (cfg.pin != 255) {
      pinMode(cfg.pin, INPUT_PULLUP);
    }
  }
}

int Buttons::update() {
  uint32_t now = millis();
  for (uint8_t i = 0; i < BUTTON_COUNT; i++) {
    if (_pins[i] == 255) continue;
    bool raw = (digitalRead(_pins[i]) == LOW);
    if (raw != _state[i]) {
      if (now - _lastChange[i] > 50) {
        _state[i] = raw;
        _lastChange[i] = now;
        if (raw) return (int)i;
      }
    }
  }
  return -1;
}

bool Buttons::isConfigured(uint8_t idx) {
  if (idx >= BUTTON_COUNT) return false;
  return _pins[idx] != 255;
}
