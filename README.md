# ESP32 Smart Parking Monitoring System (Vercel Cloud Edition)

Production-ready Arduino-framework firmware for an **ESP32 DevKit** smart parking monitoring system paired with a **Vercel-hosted online web dashboard** (deployed via GitHub) so the live parking status is accessible from **any internet connection**.

---

## 1. System Architecture

```text
[IR Sensors + Servos + 16x2 LCD]
        │  (Core 1: real-time 15 ms servo stepping, debounced IR, LCD)
        ▼
  [ESP32 DevKit (Wi-Fi STA)]
        │  (Core 0: non-blocking HTTPS POST every 3 s + instant on change)
        ▼
  https://<your-app>.vercel.app/api/telemetry  ──►  [Upstash Redis / Vercel KV]
                                                            │
  [Any Browser Worldwide] ──► https://<your-app>.vercel.app/api/status
```

- **Why no ESP32 Access Point / local WebServer?** Instead of hosting a local page at `192.168.x.x`, the ESP32 connects to your Wi-Fi router with internet access and pushes JSON updates to Vercel over HTTPS.
- **Why Core 0 FreeRTOS task?** TLS handshakes (`WiFiClientSecure`) take ~300–900 ms. Pinning HTTPS uploads to Core 0 ensures Core 1's IR debouncing, smooth SG90 servo motion, and LCD updates never stutter.

---

## 2. Repository Files

- [SmartParkingMonitor/SmartParkingMonitor.ino](SmartParkingMonitor/SmartParkingMonitor.ino) — ESP32 firmware.
- [public/index.html](public/index.html) — Online responsive dashboard served by Vercel at `/`.
- [api/telemetry.js](api/telemetry.js) — Authenticated `POST /api/telemetry` serverless endpoint for ESP32 pushes.
- [api/status.js](api/status.js) — `GET /api/status` serverless endpoint polled by the dashboard.
- [lib/store.js](lib/store.js) — Upstash Redis / Vercel KV REST persistence helper (with automatic in-memory fallback for quick testing).
- [vercel.json](vercel.json) & [package.json](package.json) — Vercel deployment configuration (zero external npm dependencies).
- [platformio.ini](platformio.ini) — Optional PlatformIO build configuration.

---

## 3. GitHub & Vercel Deployment Guide

### Step 1: Push This Repository to GitHub
> **Security Note:** Before pushing `SmartParkingMonitor.ino` to a **public** GitHub repo, consider replacing `WIFI_STA_SSID`, `WIFI_STA_PASS`, and `CLOUD_API_KEY` in the committed copy with placeholders (or keep the GitHub repository **Private**).

```bash
git init
git add .
git commit -m "Initial ESP32 Smart Parking + Vercel dashboard"
git branch -M main
git remote add origin https://github.com/<YOUR_USERNAME>/<YOUR_REPO>.git
git push -u origin main
```

### Step 2: Import into Vercel
1. Log in to [vercel.com](https://vercel.com) -> **Add New... -> Project**.
2. Import your GitHub repository (`<YOUR_USERNAME>/<YOUR_REPO>`).
3. Leave **Framework Preset** as `Other`, **Build Command** empty, and **Output Directory** as `public` (or default; Vercel automatically serves `public/index.html` and `api/*.js`).
4. Before or right after deploying, go to **Project Settings -> Environment Variables** and add:
   - `PARKING_API_KEY` = a strong secret string (e.g., `park_9f8e7d6c5b4a3210`)
5. **Add Persistent Redis Storage (Recommended for Production):**
   - Because Vercel serverless functions are stateless, link **Upstash Redis** from **Vercel Dashboard -> Storage -> Browse Marketplace -> Upstash Redis** (free tier is plenty).
   - Connecting Upstash Redis automatically adds `KV_REST_API_URL` & `KV_REST_API_TOKEN` (or `UPSTASH_REDIS_REST_URL` & `UPSTASH_REDIS_REST_TOKEN`) to your project.
6. Click **Redeploy** so the new environment variables take effect.
7. Note your live URL, e.g. `https://smart-parking-monitor.vercel.app`.

### Step 3: Point the ESP32 Firmware to Your Vercel Site
Open [SmartParkingMonitor/SmartParkingMonitor.ino](SmartParkingMonitor/SmartParkingMonitor.ino) and update lines 82–93:
```cpp
const char* const WIFI_STA_SSID        = "YourWiFiName";
const char* const WIFI_STA_PASS        = "YourWiFiPassword";
const char* const VERCEL_TELEMETRY_URL = "https://smart-parking-monitor.vercel.app/api/telemetry";
const char* const CLOUD_API_KEY        = "park_9f8e7d6c5b4a3210"; // must match PARKING_API_KEY
```
Flash the firmware to your ESP32. Any phone or PC on mobile data or any Wi-Fi network can now open `https://smart-parking-monitor.vercel.app`!

---

## 4. Wiring Table

> **Critical Electrical Safety Notes**
> 1. **Servos (5 V External Supply):** Power both SG90 servos from a dedicated **external 5 V supply (≥ 2 A)**—never from the ESP32 3.3 V pin or USB rail—and connect external `GND` to ESP32 `GND` (**common ground**).
> 2. **IR Sensors (3.3 V Logic):** ESP32 GPIOs are **not 5 V tolerant**. Power the 6 IR obstacle modules from the ESP32 `3.3V` rail so `OUT` stays at 3.3 V.

| Component | Pin / Terminal | Connect To (ESP32 / Power) | Notes |
| --- | --- | --- | --- |
| **16x2 I2C LCD (`0x27`)** | `SDA` | **GPIO 21** | Hardware I2C SDA |
| | `SCL` | **GPIO 22** | Hardware I2C SCL |
| | `VCC` / `GND` | `5V` / `GND` | Backlight requires 5 V |
| **Slot 1–4 IR Sensors** | `OUT` | **GPIO 32, 33, 25, 26** | Active `LOW` (`IR_ACTIVE_LEVEL`) |
| **Entrance / Exit IR** | `OUT` | **GPIO 19, 27** | Active `LOW` |
| **All 6 IR Sensors** | `VCC` / `GND` | `3.3V` / `GND` | Safe 3.3 V GPIO logic |
| **Entrance / Exit SG90** | `Signal` | **GPIO 13, 14** | 50 Hz PWM (`LEDC` timers 0 & 1) |
| **Both SG90 Servos** | `VCC` / `GND` | **External 5 V (+)** / **Common `GND`** | Prevents brownout resets |

---

## 5. Arduino IDE & PlatformIO Setup

### Required Libraries
1. **`ESP32Servo`** (`v3.0.5` or `v1.1.x`–`v3.x`)
2. **`LiquidCrystal_I2C`** by Frank de Brabander (`v1.1.4`)
   > *Note:* During compilation, Arduino IDE prints `WARNING: library LiquidCrystal I2C claims to run on avr architecture(s)...`. This is expected and works normally on ESP32.
3. Built-in ESP32 core libraries: `WiFi`, `WiFiClientSecure`, `HTTPClient`, `Wire`.

### Arduino IDE Settings
- Board: `ESP32 Dev Module` (`esp32` core `2.0.14+` or `3.x`)
- Upload Speed: `921600` (or `115200`), Flash Frequency: `80MHz`, Serial Monitor: `115200 baud`

### PlatformIO
```bash
pio run -t upload
pio device monitor -b 115200
```

---

## 6. Testing Checklist

1. **Boot & Self-Test:** Verify servos initialize closed (`0°`), LCD shows `"Smart Parking"` / `"Self-test: OK"`, connects to Wi-Fi, then shows `"4 free space"`.
2. **Cloud Push Verification:** Open Serial Monitor (`115200 baud`) and confirm `[CLOUD] Synced to Vercel (HTTP 200, pushes=1)`.
3. **Global Web Access:** Open `https://<your-app>.vercel.app` from a phone on cellular data (4G/5G, off home Wi-Fi) and confirm the status pill says **Live**.
4. **Sensors & Gates:** Cover Slot 1 for >500 ms -> LCD updates to `"3 free space"`, web dashboard turns Slot 1 red within ~1–2 s. Trigger Entrance IR -> `"WELCOME"` on LCD, gate opens `90°`, closes 2 s after clear.
5. **Full-Lot Behavior:** Cover all 4 slots -> LCD shows `"PARKING FULL"`, web dashboard shows red `PARKING FULL` banner, Entrance gate stays closed on trigger while Exit gate still opens.
6. **Offline Resilience:** Unplug ESP32 -> within ~15 s, the Vercel dashboard updates to `ESP32 Offline — last telemetry received ...`.

---

## 7. Troubleshooting

| Symptom | Cause | Fix |
| --- | --- | --- |
| **`HTTP 401` in Serial Monitor** | `CLOUD_API_KEY` does not match Vercel `PARKING_API_KEY` | Ensure both strings match exactly, then **Redeploy** on Vercel after changing env vars. |
| **`HTTP 500` in Serial Monitor** | `PARKING_API_KEY` not set on Vercel | Add `PARKING_API_KEY` in Vercel Project Settings -> Environment Variables and redeploy. |
| **`HTTP -1` / connection failed** | Wrong URL, router has no internet, or missing `https://` | Verify `VERCEL_TELEMETRY_URL` starts with `https://` and ends with `/api/telemetry`, and test the router's internet connection. |
| **Dashboard resets to `Waiting for ESP32`** | Vercel Redis not linked (running in ephemeral memory fallback) | Link **Upstash Redis** in Vercel Marketplace so state persists across serverless instances. |
| **Blank LCD / Servo Brownout** | Wrong I2C address (`0x3F`) or servo powered from ESP32 | Check `LCD_I2C_ADDR` (`0x27`/`0x3F`) and contrast pot; use external 5 V supply + common ground for servos. |
