// ============================================================================
//  net.h — non-blocking Wi-Fi manager (single reconnect owner, exponential
//  backoff with jitter, periodic driver reset), SNTP time and ArduinoOTA.
// ============================================================================
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace Net {
enum class State : uint8_t { Idle, Connecting, Connected, Backoff };

void begin(const char* ssid, const char* pass, const char* hostname, const char* otaPassword);
void update(uint32_t now);           // call every loop()
bool connected();
State state();
const char* stateName();
int32_t rssi();                      // 0 when offline (safe to call outside critical sections only)
uint32_t reconnects();               // successful reconnects since boot

bool timeValid();                    // SNTP has set the clock
uint32_t epochNow();                 // 0 if time not valid
uint32_t localDayKey();              // YYYYMMDD in Asia/Manila, 0 if time not valid
void formatLocalTime(char* buf, size_t cap);  // "HH:MM:SS" or "--:--:--"
}  // namespace Net
