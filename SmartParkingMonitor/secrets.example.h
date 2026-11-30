// ============================================================================
//  secrets.example.h  — TEMPLATE. Copy to secrets.h and fill in your values.
//  secrets.h is git-ignored, so real credentials never reach GitHub.
//
//  These values are only FIRST-BOOT DEFAULTS. After the first boot they are
//  saved to flash (NVS) and can be changed without reflashing by holding the
//  CONFIG button (GPIO 4 -> GND) during power-on to open the setup portal.
// ============================================================================
#pragma once

#define SECRET_WIFI_SSID        "your-wifi-name"
#define SECRET_WIFI_PASS        "your-wifi-password"

// Full URL of your Vercel telemetry endpoint.
#define SECRET_TELEMETRY_URL    "https://your-project.vercel.app/api/telemetry"

// Must equal PARKING_API_KEY (or PARKING_API_KEY_NEXT) in Vercel.
// Generate one with:  openssl rand -hex 24
#define SECRET_API_KEY          "paste-your-PARKING_API_KEY-here"

// Short id for this lot (lowercase letters, digits, dashes; max 32 chars).
#define SECRET_DEVICE_ID        "lot-a"

// Password for over-the-air updates on your local network (ArduinoOTA).
#define SECRET_OTA_PASSWORD     "change-me-ota"

// Password for the setup portal access point "ParkingSetup".
#define SECRET_PORTAL_PASSWORD  "parking-setup"
