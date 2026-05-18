#ifndef BUTTONS_H
#define BUTTONS_H

#include <Arduino.h>
#include "Storage.h"

class Buttons {
public:
  explicit Buttons(Storage& storage);
  void begin();
  int update();
  bool isConfigured(uint8_t idx);

private:
  Storage& _storage;
  uint8_t  _pins[BUTTON_COUNT];
  uint32_t _lastChange[BUTTON_COUNT];
  bool     _state[BUTTON_COUNT];
};

#endif
