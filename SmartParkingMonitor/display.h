// ============================================================================
//  display.h — 16x2 I2C LCD: auto-detects 0x27/0x3F, flicker-free diff updates,
//  timed banners, and runs "headless" (logging a fault) if no LCD is found.
// ============================================================================
#pragma once
#include <stdint.h>

namespace Display {
bool begin();                                    // false if no LCD answered
bool present();
void banner(const char* line0, const char* line1 = "", uint32_t durationMs = 0);
// Normal screen: line0 = availability, line1 = status (fault / setup / arriving).
void update(uint32_t now, uint8_t available, uint8_t inTransit, const char* statusLine);
}  // namespace Display
