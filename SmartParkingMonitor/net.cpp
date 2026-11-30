#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <esp_task_wdt.h>
#include <time.h>
#include "net.h"
#include "config.h"
#include "applog.h"
#include "storage.h"

namespace {
Net::State st = Net::State::Idle;
char ssid_[33] = "";
char pass_[65] = "";
char host_[40] = "parking";
char otaPass_[33] = "";

uint32_t attemptStartMs = 0;
uint32_t backoffUntilMs = 0;
uint32_t consecutiveFailures = 0;
uint32_t reconnectCount = 0;
bool everConnected = false;
bool sntpStarted = false;
bool otaStarted = false;

volatile bool evtGotIp = false;
volatile bool evtDisconnected = false;
volatile bool evtLostIp = false;
volatile uint8_t lastDisconnectReason = 0;

void onWiFiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
  switch (event) {
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:       evtGotIp = true; break;
    case ARDUINO_EVENT_WIFI_STA_LOST_IP:      evtLostIp = true; break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      lastDisconnectReason = info.wifi_sta_disconnected.reason;
      evtDisconnected = true;
      break;
    default: break;
  }
}

uint32_t backoffMs(uint32_t failures) {
  const uint32_t shift = failures > 0 ? (failures - 1 > 5 ? 5 : failures - 1) : 0;
  uint32_t base = WIFI_BACKOFF_MIN_MS << shift;
  if (base > WIFI_BACKOFF_MAX_MS) base = WIFI_BACKOFF_MAX_MS;
  // +/-20% jitter so many devices do not retry in lock-step.
  const int32_t jitter = static_cast<int32_t>(base / 5);
  const int32_t delta = static_cast<int32_t>(esp_random() % (2 * jitter + 1)) - jitter;
  return static_cast<uint32_t>(static_cast<int32_t>(base) + delta);
}

void startAttempt(uint32_t now) {
  if (consecutiveFailures > 0 && consecutiveFailures % WIFI_DRIVER_RESET_AFTER == 0) {
    logEvent("WIFI", "%lu failures in a row - resetting Wi-Fi driver",
             static_cast<unsigned long>(consecutiveFailures));
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);
    WiFi.mode(WIFI_STA);
  }
  WiFi.begin(ssid_, pass_);
  attemptStartMs = now;
  st = Net::State::Connecting;
  logEvent("WIFI", "Connecting to '%s' (attempt %lu)...", ssid_,
           static_cast<unsigned long>(consecutiveFailures + 1));
}

void enterBackoff(uint32_t now) {
  consecutiveFailures++;
  const uint32_t wait = backoffMs(consecutiveFailures);
  backoffUntilMs = now + wait;
  st = Net::State::Backoff;
  logEvent("WIFI", "Offline; retrying in %lu ms", static_cast<unsigned long>(wait));
}

void startOta() {
  if (otaStarted) return;
  ArduinoOTA.setHostname(host_);
  if (otaPass_[0]) ArduinoOTA.setPassword(otaPass_);
  ArduinoOTA
      .onStart([]() { logEvent("OTA", "Update started - gates pause until it finishes"); })
      .onEnd([]() { logEvent("OTA", "Update complete, rebooting"); })
      .onProgress([](unsigned int done, unsigned int total) {
        esp_task_wdt_reset();  // flashing blocks loop(); keep the watchdog fed
        (void)done; (void)total;
      })
      .onError([](ota_error_t err) { logEvent("OTA", "Update failed (error %u)", err); });
  ArduinoOTA.begin();
  otaStarted = true;
  logEvent("OTA", "Ready as '%s.local'%s", host_, otaPass_[0] ? " (password protected)" : "");
}

void onConnected(uint32_t now) {
  (void)now;
  st = Net::State::Connected;
  if (everConnected) reconnectCount++;
  everConnected = true;
  consecutiveFailures = 0;
  logEvent("WIFI", "Connected | IP %s | RSSI %d dBm", WiFi.localIP().toString().c_str(),
           static_cast<int>(WiFi.RSSI()));
  if (!sntpStarted) {
    configTzTime(TIMEZONE_POSIX, NTP_SERVER_1, NTP_SERVER_2);
    sntpStarted = true;
  }
  startOta();
}
}  // namespace

namespace Net {

void begin(const char* ssid, const char* pass, const char* hostname, const char* otaPassword) {
  copyStr(ssid_, sizeof(ssid_), ssid);
  copyStr(pass_, sizeof(pass_), pass);
  copyStr(otaPass_, sizeof(otaPass_), otaPassword);
  snprintf(host_, sizeof(host_), "parking-%s", hostname && hostname[0] ? hostname : "lot");

  WiFi.onEvent(onWiFiEvent);
  WiFi.persistent(false);         // credentials live in our own NVS namespace
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);   // Net::update() is the only reconnect owner
  WiFi.setHostname(host_);
  if (ssid_[0] == '\0') {
    logEvent("WIFI", "No SSID configured - hold CONFIG button at boot to open the setup portal");
    st = State::Idle;
    return;
  }
  startAttempt(millis());
}

void update(uint32_t now) {
  if (evtDisconnected) {
    evtDisconnected = false;
    if (st == State::Connected) {
      logEvent("WIFI", "Disconnected (reason %u)", lastDisconnectReason);
    }
  }
  if (evtLostIp) {
    evtLostIp = false;
    logEvent("WIFI", "DHCP lease lost");
  }
  evtGotIp = false;

  switch (st) {
    case State::Idle:
      break;
    case State::Connecting:
      if (WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0)) {
        onConnected(now);
      } else if ((uint32_t)(now - attemptStartMs) >= WIFI_ATTEMPT_TIMEOUT_MS) {
        WiFi.disconnect(false, false);
        enterBackoff(now);
      }
      break;
    case State::Connected:
      if (WiFi.status() != WL_CONNECTED) {
        consecutiveFailures = 0;
        enterBackoff(now);  // short first backoff (~2 s), then grows
      } else if (otaStarted) {
        ArduinoOTA.handle();
      }
      break;
    case State::Backoff:
      if ((int32_t)(now - backoffUntilMs) >= 0) startAttempt(now);
      break;
  }
}

bool connected() { return st == State::Connected; }
State state() { return st; }
const char* stateName() {
  switch (st) {
    case State::Idle:       return "idle";
    case State::Connecting: return "connecting";
    case State::Connected:  return "connected";
    case State::Backoff:    return "backoff";
  }
  return "unknown";
}
int32_t rssi() { return connected() ? WiFi.RSSI() : 0; }
uint32_t reconnects() { return reconnectCount; }

bool timeValid() { return time(nullptr) > 1700000000; }  // after Nov 2023
uint32_t epochNow() { return timeValid() ? static_cast<uint32_t>(time(nullptr)) : 0; }

uint32_t localDayKey() {
  if (!timeValid()) return 0;
  time_t t = time(nullptr);
  struct tm lt;
  localtime_r(&t, &lt);
  return static_cast<uint32_t>((lt.tm_year + 1900) * 10000 + (lt.tm_mon + 1) * 100 + lt.tm_mday);
}

void formatLocalTime(char* buf, size_t cap) {
  if (!timeValid()) { snprintf(buf, cap, "--:--:--"); return; }
  time_t t = time(nullptr);
  struct tm lt;
  localtime_r(&t, &lt);
  strftime(buf, cap, "%H:%M:%S", &lt);
}

}  // namespace Net
