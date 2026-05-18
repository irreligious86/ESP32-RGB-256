#ifndef PLAYER_H
#define PLAYER_H

#include <Arduino.h>
#include <Adafruit_NeoPixel.h>
#include "Storage.h"
#include "Matrix.h"

class Player {
public:
  Player(Adafruit_NeoPixel& strip, Storage& storage);
  void begin();
  void update();
  void play(uint8_t btnIdx);
  void stop();
  bool isPlaying() const;

private:
  Adafruit_NeoPixel& _strip;
  Storage&           _storage;

  enum State { IDLE, FADE_IN, FADE_OUT, PAUSE, TRANSITION_OUT, TRANSITION_IN };
  State    _state;
  uint8_t  _btnIdx;
  uint32_t _stateStart;
  uint8_t  _cycle;
  uint32_t _playStart;
  EffectConfig _fx;
  uint8_t  _imgBuf[IMAGE_SIZE];
  uint8_t  _prevImg[IMAGE_SIZE];

  void loadImage(uint8_t btnIdx);
  void render(float brightness);
  void renderTransition(float t);
};

#endif
