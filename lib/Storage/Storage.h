#ifndef STORAGE_H
#define STORAGE_H

#include <Arduino.h>
#include <SPIFFS.h>
#include "Matrix.h"

#define STORAGE_NS      "rgbmatrix"
#define IMAGE_SLOTS     20
#define IMAGE_SIZE      (NUM_LEDS * 3)
#define BUTTON_COUNT    20
#define CONFIG_MAGIC    0xDEADBEEF

struct ButtonConfig {
  uint8_t pin;
  uint8_t imageId;
};

struct EffectConfig {
  uint8_t  riseSpeed;
  uint8_t  fallSpeed;
  uint16_t pauseMs;
  uint8_t  cycles;
  uint16_t maxDuration;
};

struct UIConfig {
  uint8_t language;
  uint8_t theme;
};

struct DeviceConfig {
  ButtonConfig buttons[BUTTON_COUNT];
  EffectConfig effect;
  UIConfig     ui;
  uint32_t     magic;
};

class Storage {
public:
  Storage();
  bool begin();
  void end();
  bool initDefaults();

  bool getImage(uint8_t slot, uint8_t* buf);
  bool setImage(uint8_t slot, const uint8_t* buf);
  bool hasImage(uint8_t slot);
  bool clearImage(uint8_t slot);

  bool getButton(uint8_t idx, ButtonConfig& cfg);
  bool setButton(uint8_t idx, const ButtonConfig& cfg);

  bool getEffect(EffectConfig& cfg);
  bool setEffect(const EffectConfig& cfg);

  bool getUI(UIConfig& cfg);
  bool setUI(const UIConfig& cfg);

private:
  char _keyBuf[16];
  DeviceConfig _cfg;
  bool _cfgLoaded;

  const char* imagePath(uint8_t slot);
  bool loadConfig();
  bool saveConfig();
};

#endif
