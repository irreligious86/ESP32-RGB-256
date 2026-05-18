#ifndef MATRIX_H
#define MATRIX_H

#include <Arduino.h>

#define MATRIX_WIDTH  16
#define MATRIX_HEIGHT 16
#define NUM_LEDS      (MATRIX_WIDTH * MATRIX_HEIGHT)
#define MATRIX_LAYOUT 1   // 1 = зигзаг, 0 = линейная

static inline uint16_t XY(uint8_t x, uint8_t y) {
  if (x >= MATRIX_WIDTH)  x = MATRIX_WIDTH - 1;
  if (y >= MATRIX_HEIGHT) y = MATRIX_HEIGHT - 1;
  // зеркало лево-право
  x = (MATRIX_WIDTH - 1) - x;
#if MATRIX_LAYOUT == 1
  if (y & 1) return (y + 1) * MATRIX_WIDTH - 1 - x;
  else       return y * MATRIX_WIDTH + x;
#else
  return y * MATRIX_WIDTH + x;
#endif
}

#endif
