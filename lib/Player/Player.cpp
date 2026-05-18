#include "Player.h"

Player::Player(Adafruit_NeoPixel& strip, Storage& storage)
  : _strip(strip), _storage(storage),
    _state(IDLE), _btnIdx(255), _cycle(0), _playStart(0) {}

void Player::begin() {
  _storage.getEffect(_fx);
}

void Player::play(uint8_t btnIdx) {
  ButtonConfig cfg;
  if (!_storage.getButton(btnIdx, cfg)) return;
  if (cfg.imageId == 255 || cfg.imageId >= IMAGE_SLOTS) return;
  if (!_storage.hasImage(cfg.imageId)) return;

  if (_state != IDLE) {
    memcpy(_prevImg, _imgBuf, IMAGE_SIZE);
    _state = TRANSITION_OUT;
    _stateStart = millis();
    loadImage(btnIdx);
    _btnIdx = btnIdx;
    _cycle = 0;
    _playStart = millis();
    return;
  }

  _btnIdx = btnIdx;
  _cycle = 0;
  _playStart = millis();
  loadImage(btnIdx);
  _state = FADE_IN;
  _stateStart = millis();
  render(0.0f);
}

void Player::stop() {
  _state = IDLE;
  _strip.clear();
  _strip.show();
}

bool Player::isPlaying() const {
  return _state != IDLE;
}

void Player::loadImage(uint8_t btnIdx) {
  ButtonConfig cfg;
  _storage.getButton(btnIdx, cfg);
  _storage.getImage(cfg.imageId, _imgBuf);
}

void Player::render(float brightness) {
  uint8_t b = (uint8_t)(brightness * 255.0f);
  for (uint16_t i = 0; i < NUM_LEDS; i++) {
    uint16_t o = i * 3;
    uint8_t r = _imgBuf[o + 0];
    uint8_t g = _imgBuf[o + 1];
    uint8_t bl = _imgBuf[o + 2];
    _strip.setPixelColor(i, _strip.Color((r * b) >> 8, (g * b) >> 8, (bl * b) >> 8));
  }
  _strip.show();
}

void Player::renderTransition(float t) {
  uint8_t tb = (uint8_t)(t * 255.0f);
  for (uint16_t i = 0; i < NUM_LEDS; i++) {
    uint16_t o = i * 3;
    uint8_t r0 = _prevImg[o + 0], g0 = _prevImg[o + 1], b0 = _prevImg[o + 2];
    uint8_t r1 = _imgBuf[o + 0], g1 = _imgBuf[o + 1], b1 = _imgBuf[o + 2];
    uint8_t r = (uint8_t)(((uint16_t)r0 * (255 - tb) + (uint16_t)r1 * tb) >> 8);
    uint8_t g = (uint8_t)(((uint16_t)g0 * (255 - tb) + (uint16_t)g1 * tb) >> 8);
    uint8_t b = (uint8_t)(((uint16_t)b0 * (255 - tb) + (uint16_t)b1 * tb) >> 8);
    _strip.setPixelColor(i, _strip.Color(r, g, b));
  }
  _strip.show();
}

void Player::update() {
  if (_state == IDLE) return;
  uint32_t now = millis();

  if (now - _playStart > (uint32_t)_fx.maxDuration * 1000UL) {
    stop();
    return;
  }

  uint32_t elapsed = now - _stateStart;

  switch (_state) {
    case TRANSITION_OUT: {
      uint32_t dur = 200;
      if (elapsed >= dur) {
        _state = TRANSITION_IN;
        _stateStart = now;
        renderTransition(0.0f);
      } else {
        renderTransition(1.0f - ((float)elapsed / (float)dur));
      }
      break;
    }
    case TRANSITION_IN: {
      uint32_t dur = 200;
      if (elapsed >= dur) {
        _state = FADE_IN;
        _stateStart = now;
        render(0.0f);
      } else {
        renderTransition((float)elapsed / (float)dur);
      }
      break;
    }
    case FADE_IN: {
      uint32_t total = 255U * _fx.riseSpeed;
      if (elapsed >= total) {
        render(1.0f);
        _state = FADE_OUT;
        _stateStart = now;
      } else {
        render((float)elapsed / (float)total);
      }
      break;
    }
    case FADE_OUT: {
      uint32_t total = 255U * _fx.fallSpeed;
      if (elapsed >= total) {
        render(0.0f);
        _cycle++;
        if (_cycle >= _fx.cycles) {
          _state = IDLE;
          _strip.clear();
          _strip.show();
        } else {
          _state = PAUSE;
          _stateStart = now;
        }
      } else {
        float t = 1.0f - ((float)elapsed / (float)total);
        render(t);
      }
      break;
    }
    case PAUSE: {
      if (elapsed >= _fx.pauseMs) {
        _state = FADE_IN;
        _stateStart = now;
      }
      break;
    }
    default:
      break;
  }
}
