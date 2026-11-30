// ============================================================================
//  secrets.h — REAL credentials. LOCAL ONLY, git-ignored. Never commit.
//  First-boot defaults only: after that they live in NVS and can be changed
//  from the setup portal (hold CONFIG / GPIO 4 to GND during power-on).
// ============================================================================
#pragma once

// NOTE: this Wi-Fi password was once pushed to GitHub. Change it on the router,
// then update it here (or via the setup portal).
#define SECRET_WIFI_SSID        "Laurente"
#define SECRET_WIFI_PASS        "Laurente322"

// Vercel telemetry endpoint.
#define SECRET_TELEMETRY_URL    "https://parkingspacemonitoringsystem.vercel.app/api/telemetry"

// Must equal PARKING_API_KEY in Vercel (and in .env.local).
#define SECRET_API_KEY          "35a2f05d59cc18f51c2b65a41635143fb92a408b9c07fff6"

#define SECRET_DEVICE_ID        "lot-a"
#define SECRET_OTA_PASSWORD     "o3oNqMegDlvg"
#define SECRET_PORTAL_PASSWORD  "wX51XPbZb20A"
