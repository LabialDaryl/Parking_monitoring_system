#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include "portal.h"
#include "config.h"
#include "applog.h"

namespace {
WebServer* server = nullptr;
DNSServer dns;
DeviceSettings* cfg = nullptr;
bool isActive = false;
uint32_t startedMs = 0;
uint32_t restartAtMs = 0;
char ap[40] = "ParkingSetup";

String esc(const char* s) {
  String out;
  for (; s && *s; ++s) {
    switch (*s) {
      case '&': out += F("&amp;"); break;
      case '<': out += F("&lt;"); break;
      case '>': out += F("&gt;"); break;
      case '"': out += F("&quot;"); break;
      case '\'': out += F("&#39;"); break;
      default: out += *s;
    }
  }
  return out;
}

bool validDeviceId(const String& v) {
  if (v.length() < 1 || v.length() > 32) return false;
  for (size_t i = 0; i < v.length(); ++i) {
    const char c = v[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
  }
  return true;
}

const char PAGE_HEAD[] PROGMEM =
    "<!DOCTYPE html><html lang='en'><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Parking setup</title><style>"
    "body{font-family:system-ui,sans-serif;max-width:480px;margin:24px auto;padding:0 16px;color:#111}"
    "label{display:block;margin-top:14px;font-weight:600}"
    "input{width:100%;box-sizing:border-box;padding:10px;font-size:16px;margin-top:4px;border:1px solid #bbb;border-radius:8px}"
    "small{color:#555}button{margin-top:20px;width:100%;padding:12px;font-size:16px;font-weight:700;"
    "background:#065f46;color:#fff;border:0;border-radius:8px}.err{color:#991b1b;font-weight:600}"
    "</style></head><body><h1>Smart Parking setup</h1>";

void sendForm(const String& error = "") {
  String html = FPSTR(PAGE_HEAD);
  html += F("<p>Firmware " FW_VERSION ". Leave a password field empty to keep the saved value.</p>");
  if (error.length()) html += "<p class='err'>" + esc(error.c_str()) + "</p>";
  html += F("<form method='post' action='/save'>");
  html += "<label>Wi-Fi name (SSID)<input name='ssid' maxlength='32' required value='" + esc(cfg->ssid) + "'></label>";
  html += F("<label>Wi-Fi password<input name='pass' type='password' maxlength='64' placeholder='(unchanged)'></label>");
  html += "<label>Telemetry URL<input name='url' type='url' maxlength='160' required value='" + esc(cfg->url) +
          "'><small>https://your-app.vercel.app/api/telemetry</small></label>";
  html += F("<label>API key<input name='key' type='password' maxlength='80' placeholder='(unchanged)'>"
            "<small>Must match PARKING_API_KEY in Vercel</small></label>");
  html += "<label>Device id<input name='dev' maxlength='32' pattern='[a-z0-9-]{1,32}' required value='" +
          esc(cfg->deviceId) + "'><small>lowercase letters, digits, dashes</small></label>";
  html += F("<label>OTA update password<input name='ota' type='password' maxlength='32' placeholder='(unchanged)'></label>");
  html += F("<button type='submit'>Save and restart</button></form></body></html>");
  server->send(200, "text/html", html);
}

void handleSave() {
  const String ssid = server->arg("ssid");
  const String url = server->arg("url");
  const String dev = server->arg("dev");
  if (ssid.length() < 1 || ssid.length() > 32) return sendForm("Wi-Fi name must be 1-32 characters.");
  if (!url.startsWith("https://") || url.length() > 160) return sendForm("Telemetry URL must start with https://");
  if (!validDeviceId(dev)) return sendForm("Device id: 1-32 lowercase letters, digits or dashes.");

  copyStr(cfg->ssid, sizeof(cfg->ssid), ssid.c_str());
  copyStr(cfg->url, sizeof(cfg->url), url.c_str());
  copyStr(cfg->deviceId, sizeof(cfg->deviceId), dev.c_str());
  if (server->arg("pass").length()) copyStr(cfg->pass, sizeof(cfg->pass), server->arg("pass").c_str());
  if (server->arg("key").length()) copyStr(cfg->apiKey, sizeof(cfg->apiKey), server->arg("key").c_str());
  if (server->arg("ota").length()) copyStr(cfg->otaPass, sizeof(cfg->otaPass), server->arg("ota").c_str());

  if (!Storage::saveSettings(*cfg)) return sendForm("Could not save to flash. Try again.");
  logEvent("PORTAL", "Settings saved for SSID '%s', device '%s' - restarting", cfg->ssid, cfg->deviceId);
  String html = FPSTR(PAGE_HEAD);
  html += F("<p>Saved. The controller is restarting and will join your Wi-Fi.</p></body></html>");
  server->send(200, "text/html", html);
  restartAtMs = millis() + 1500;
  if (restartAtMs == 0) restartAtMs = 1;
}
}  // namespace

namespace Portal {

bool requested() {
  pinMode(PIN_CONFIG_BUTTON, INPUT_PULLUP);
  delay(20);  // setup() only: let the pull-up settle
  return digitalRead(PIN_CONFIG_BUTTON) == LOW;
}

void begin(DeviceSettings& settings) {
  cfg = &settings;
  snprintf(ap, sizeof(ap), "ParkingSetup-%s", settings.deviceId[0] ? settings.deviceId : "lot");
  WiFi.persistent(false);
  WiFi.mode(WIFI_AP);
  const bool pwOk = strlen(settings.portalPass) >= 8;  // WPA2 needs >= 8 chars
  WiFi.softAP(ap, pwOk ? settings.portalPass : nullptr);
  delay(100);
  dns.start(53, "*", WiFi.softAPIP());

  server = new WebServer(80);
  server->on("/", HTTP_GET, []() { sendForm(); });
  server->on("/save", HTTP_POST, handleSave);
  server->onNotFound([]() {  // captive-portal redirect for phone OS checks
    server->sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
    server->send(302, "text/plain", "");
  });
  server->begin();
  isActive = true;
  startedMs = millis();
  logEvent("PORTAL", "Setup portal on AP '%s'%s at http://%s/", ap,
           pwOk ? " (WPA2)" : " (OPEN - set a portal password of 8+ chars)",
           WiFi.softAPIP().toString().c_str());
}

void update(uint32_t now) {
  if (!isActive) return;
  dns.processNextRequest();
  server->handleClient();
  if (restartAtMs && (int32_t)(now - restartAtMs) >= 0) ESP.restart();
  if ((uint32_t)(now - startedMs) >= PORTAL_TIMEOUT_MS) {
    logEvent("PORTAL", "Timed out - restarting into normal mode");
    ESP.restart();
  }
}

bool active() { return isActive; }
const char* apName() { return ap; }

}  // namespace Portal
