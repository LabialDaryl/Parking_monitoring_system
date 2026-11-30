#include <Arduino.h>
#include <Preferences.h>
#include <string.h>
#include "storage.h"
#include "applog.h"
#include "config.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "Missing secrets.h - copy SmartParkingMonitor/secrets.example.h to secrets.h and fill it in."
#endif

namespace {
Preferences prefs;
bool nvsOk = false;
uint32_t lastCounterSaveMs = 0;
constexpr const char* NS = "parking";
constexpr uint32_t SETTINGS_VERSION = 1;

// Fingerprint of the compiled-in secrets.h values. When you edit secrets.h and
// reflash, the fingerprint changes and NVS is re-seeded from the new values.
// Changes made in the setup portal persist until secrets.h changes again.
uint32_t secretsFingerprint() {
  const char* parts[] = { SECRET_WIFI_SSID, SECRET_WIFI_PASS, SECRET_TELEMETRY_URL,
                          SECRET_API_KEY, SECRET_DEVICE_ID, SECRET_OTA_PASSWORD,
                          SECRET_PORTAL_PASSWORD };
  uint32_t h = 2166136261u;  // FNV-1a
  for (const char* p : parts) {
    for (; *p; ++p) { h ^= static_cast<uint8_t>(*p); h *= 16777619u; }
    h ^= 0xFFu; h *= 16777619u;  // separator
  }
  return h;
}

void loadStr(const char* key, char* dst, size_t cap, const char* fallback) {
  String v = prefs.isKey(key) ? prefs.getString(key, "") : String("");
  copyStr(dst, cap, v.length() ? v.c_str() : fallback);
}
}  // namespace

void copyStr(char* dst, size_t cap, const char* src) {
  if (!dst || cap == 0) return;
  strncpy(dst, src ? src : "", cap - 1);
  dst[cap - 1] = '\0';
}

bool DeviceSettings::cloudReady() const {
  return url[0] && apiKey[0] &&
         strstr(url, "YOUR-PROJECT") == nullptr && strstr(url, "your-project") == nullptr &&
         strstr(apiKey, "CHANGE_ME") == nullptr && strstr(apiKey, "paste-your") == nullptr &&
         strncmp(url, "https://", 8) == 0;
}

namespace Storage {

bool begin() {
  nvsOk = prefs.begin(NS, false);
  if (!nvsOk) logEvent("NVS", "ERROR: could not open NVS namespace '%s'", NS);
  return nvsOk;
}

bool healthy() { return nvsOk; }

void loadSettings(DeviceSettings& s) {
  const uint32_t fp = secretsFingerprint();
  if (!nvsOk || prefs.getUInt("cfg_ver", 0) != SETTINGS_VERSION || prefs.getUInt("seed_fp", 0) != fp) {
    // First boot, secrets.h changed, or NVS unavailable: seed from secrets.h.
    copyStr(s.ssid, sizeof(s.ssid), SECRET_WIFI_SSID);
    copyStr(s.pass, sizeof(s.pass), SECRET_WIFI_PASS);
    copyStr(s.url, sizeof(s.url), SECRET_TELEMETRY_URL);
    copyStr(s.apiKey, sizeof(s.apiKey), SECRET_API_KEY);
    copyStr(s.deviceId, sizeof(s.deviceId), SECRET_DEVICE_ID);
    copyStr(s.otaPass, sizeof(s.otaPass), SECRET_OTA_PASSWORD);
    copyStr(s.portalPass, sizeof(s.portalPass), SECRET_PORTAL_PASSWORD);
    if (nvsOk) {
      saveSettings(s);
      prefs.putUInt("seed_fp", fp);
      logEvent("NVS", "Settings seeded from secrets.h");
    }
    return;
  }
  loadStr("ssid", s.ssid, sizeof(s.ssid), SECRET_WIFI_SSID);
  loadStr("pass", s.pass, sizeof(s.pass), SECRET_WIFI_PASS);
  loadStr("url", s.url, sizeof(s.url), SECRET_TELEMETRY_URL);
  loadStr("key", s.apiKey, sizeof(s.apiKey), SECRET_API_KEY);
  loadStr("dev", s.deviceId, sizeof(s.deviceId), SECRET_DEVICE_ID);
  loadStr("ota", s.otaPass, sizeof(s.otaPass), SECRET_OTA_PASSWORD);
  loadStr("ppw", s.portalPass, sizeof(s.portalPass), SECRET_PORTAL_PASSWORD);
}

bool saveSettings(const DeviceSettings& s) {
  if (!nvsOk) return false;
  bool ok = true;
  ok &= prefs.putString("ssid", s.ssid) > 0 || s.ssid[0] == '\0';
  ok &= prefs.putString("pass", s.pass) > 0 || s.pass[0] == '\0';
  ok &= prefs.putString("url", s.url) > 0 || s.url[0] == '\0';
  ok &= prefs.putString("key", s.apiKey) > 0 || s.apiKey[0] == '\0';
  ok &= prefs.putString("dev", s.deviceId) > 0 || s.deviceId[0] == '\0';
  ok &= prefs.putString("ota", s.otaPass) > 0 || s.otaPass[0] == '\0';
  ok &= prefs.putString("ppw", s.portalPass) > 0 || s.portalPass[0] == '\0';
  ok &= prefs.putUInt("cfg_ver", SETTINGS_VERSION) > 0;
  if (!ok) logEvent("NVS", "ERROR: failed to save settings");
  return ok;
}

void loadCounters(Counters& out) {
  Counters c;
  if (nvsOk && prefs.getBytesLength("cnt") == sizeof(Counters)) {
    prefs.getBytes("cnt", &c, sizeof(Counters));
  }
  if (!c.valid()) c = Counters();
  out = c;
  logEvent("NVS", "Counters restored: entries=%lu exits=%lu denied=%lu",
           static_cast<unsigned long>(out.entries), static_cast<unsigned long>(out.exits),
           static_cast<unsigned long>(out.denied));
}

void saveCountersIfDue(const Counters& c, bool& dirty, uint32_t now, bool force) {
  if (!nvsOk || !dirty) return;
  if (!force && (uint32_t)(now - lastCounterSaveMs) < COUNTER_SAVE_INTERVAL_MS) return;
  if (prefs.putBytes("cnt", &c, sizeof(Counters)) == sizeof(Counters)) {
    dirty = false;
    lastCounterSaveMs = now;
  } else {
    logEvent("NVS", "ERROR: counter save failed");
    lastCounterSaveMs = now;  // avoid hammering a failing flash
  }
}

}  // namespace Storage
