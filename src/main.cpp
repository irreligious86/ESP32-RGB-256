#include <Arduino.h>
#include <Adafruit_NeoPixel.h>

#define LED_PIN     9
#define NUM_LEDS    256
#define BRIGHTNESS  77          // ~30% от 255
#define MAX_ACTIVE  3           // не более 3 пикселей одновременно

Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);

struct ActivePixel {
  int16_t idx;
  uint32_t color;
};

ActivePixel active[MAX_ACTIVE];
uint8_t activeCount = 0;

// ---------- helpers ----------
static inline uint32_t randomTestColor() {
  // 50/50 — циан или зелёный
  return (random(2) == 0)
    ? strip.Color(0, 255, 255)   // циан
    : strip.Color(0, 255, 0);    // зелёный
}

static bool isAlreadyActive(int16_t idx) {
  for (uint8_t i = 0; i < activeCount; i++) {
    if (active[i].idx == idx) return true;
  }
  return false;
}

static void addPixel() {
  if (activeCount >= MAX_ACTIVE) return;
  int16_t idx;
  uint16_t attempts = 0;
  do {
    idx = random(NUM_LEDS);
    if (++attempts > 500) return; // защита от зацикливания
  } while (isAlreadyActive(idx));

  active[activeCount].idx = idx;
  active[activeCount].color = randomTestColor();
  activeCount++;
}

static void removeRandomPixel() {
  if (activeCount == 0) return;
  uint8_t pos = random(activeCount);
  // сдвигаем массив, удаляя элемент pos
  for (uint8_t i = pos; i < activeCount - 1; i++) {
    active[i] = active[i + 1];
  }
  activeCount--;
}

static void redraw() {
  strip.clear();
  for (uint8_t i = 0; i < activeCount; i++) {
    strip.setPixelColor(active[i].idx, active[i].color);
  }
  strip.show();
}

// ---------- Setup / Loop ----------
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println(F("\nRGB Matrix test — pin 9"));

  strip.begin();
  strip.setBrightness(BRIGHTNESS);
  strip.clear();
  strip.show();

  randomSeed(esp_random());
  Serial.println(F("Test started: random cyan/green pixels, max 3 active"));
}

void loop() {
  static uint32_t lastUpdate = 0;
  if (millis() - lastUpdate >= 250) {   // каждые 250 мс
    lastUpdate = millis();

    uint8_t r = random(100);
    if (activeCount < MAX_ACTIVE && r < 60) {
      addPixel();                       // 60% — зажечь новый
    } else if (activeCount > 0 && r < 90) {
      removeRandomPixel();              // 30% — погасить старый
    }
    // 10% — ничего не менять

    redraw();
  }
}
