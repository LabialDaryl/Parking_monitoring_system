// ============================================================================
//  storage.h — NVS (flash) persistence for device settings and counters.
//  Settings replace hardcoded credentials: secrets.h only seeds the first boot.
// ============================================================================
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "occupancy.h"

struct DeviceSettings {
  char ssid[33]        = "";
  char pass[65]        = "";
  char url[161]        = "";
  char apiKey[81]      = "";
  char deviceId[33]    = "";
  char otaPass[33]     = "";
  char portalPass[33]  = "";

  bool hasWifi() const { return ssid[0] != '\0'; }
  bool cloudReady() const;   // URL + key set and not placeholders
};

namespace Storage {
bool begin();                                   // opens NVS; false on failure
void loadSettings(DeviceSettings& out);         // NVS, falling back to secrets.h defaults
bool saveSettings(const DeviceSettings& s);
void loadCounters(Counters& out);
// Saves when dirty and at most every COUNTER_SAVE_INTERVAL_MS (protects flash wear).
void saveCountersIfDue(const Counters& c, bool& dirty, uint32_t now, bool force = false);
bool healthy();
}  // namespace Storage

// Copy with guaranteed NUL termination.
void copyStr(char* dst, size_t cap, const char* src);
