#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <string.h>
#include "display.h"
#include "config.h"
#include "applog.h"

namespace {
LiquidCrystal_I2C* lcd = nullptr;
char cache0[LCD_COLS + 1] = "";
char cache1[LCD_COLS + 1] = "";
char banner0[LCD_COLS + 1] = "";
char banner1[LCD_COLS + 1] = "";
bool bannerActive = false;
uint32_t bannerStart = 0;
uint32_t bannerDuration = LCD_BANNER_DURATION_MS;

bool probe(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

void pad(char* dst, const char* src) {
  snprintf(dst, LCD_COLS + 1, "%-16.16s", src ? src : "");
}

void writeIfChanged(const char* l0, const char* l1) {
  if (!lcd) return;
  char b0[LCD_COLS + 1], b1[LCD_COLS + 1];
  pad(b0, l0);
  pad(b1, l1);
  if (strncmp(b0, cache0, LCD_COLS) != 0) {
    lcd->setCursor(0, 0);
    lcd->print(b0);
    memcpy(cache0, b0, sizeof(b0));
  }
  if (strncmp(b1, cache1, LCD_COLS) != 0) {
    lcd->setCursor(0, 1);
    lcd->print(b1);
    memcpy(cache1, b1, sizeof(b1));
  }
}
}  // namespace

namespace Display {

bool begin() {
  Wire.begin(PIN_LCD_SDA, PIN_LCD_SCL);
  uint8_t addr = 0;
  if (probe(LCD_ADDR_PRIMARY)) addr = LCD_ADDR_PRIMARY;
  else if (probe(LCD_ADDR_ALTERNATE)) addr = LCD_ADDR_ALTERNATE;

  if (addr == 0) {
    logEvent("LCD", "FAULT: no LCD at 0x%02X or 0x%02X - running headless",
             LCD_ADDR_PRIMARY, LCD_ADDR_ALTERNATE);
    return false;
  }
  lcd = new LiquidCrystal_I2C(addr, LCD_COLS, LCD_ROWS);
  lcd->init();
  lcd->backlight();
  lcd->clear();
  logEvent("LCD", "Initialized at I2C 0x%02X (SDA=%u, SCL=%u)", addr, PIN_LCD_SDA, PIN_LCD_SCL);
  return true;
}

bool present() { return lcd != nullptr; }

void banner(const char* l0, const char* l1, uint32_t durationMs) {
  pad(banner0, l0);
  pad(banner1, l1);
  bannerActive = true;
  bannerStart = millis();
  bannerDuration = durationMs ? durationMs : LCD_BANNER_DURATION_MS;
  writeIfChanged(banner0, banner1);
}

void update(uint32_t now, uint8_t available, uint8_t inTransit, const char* statusLine) {
  if (bannerActive) {
    if ((uint32_t)(now - bannerStart) < bannerDuration) {
      writeIfChanged(banner0, banner1);
      return;
    }
    bannerActive = false;
  }
  char l0[LCD_COLS + 1];
  char l1[LCD_COLS + 1];
  if (available == 0) {
    snprintf(l0, sizeof(l0), "PARKING FULL");
  } else {
    snprintf(l0, sizeof(l0), "%u free space", available);
  }
  if (statusLine && statusLine[0]) {
    snprintf(l1, sizeof(l1), "%s", statusLine);
  } else if (inTransit > 0) {
    snprintf(l1, sizeof(l1), inTransit == 1 ? "%u car arriving" : "%u cars arriving", inTransit);
  } else {
    l1[0] = '\0';
  }
  writeIfChanged(l0, l1);
}

}  // namespace Display
