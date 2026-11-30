// ============================================================================
//  portal.h — setup portal. Hold the CONFIG button (GPIO 4 -> GND) at power-on,
//  or boot with no Wi-Fi configured, and the ESP32 starts an access point
//  "ParkingSetup-<id>". Join it from a phone; a form opens (captive portal) to
//  set Wi-Fi, telemetry URL, API key and device id. Gates keep working while
//  the portal runs. Saving reboots into normal mode.
// ============================================================================
#pragma once
#include <stdint.h>
#include "storage.h"

namespace Portal {
bool requested();                         // CONFIG button held at boot
void begin(DeviceSettings& settings);     // starts AP + DNS + web server
void update(uint32_t now);                // call every loop() while active
bool active();
const char* apName();
}  // namespace Portal
