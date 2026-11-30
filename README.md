# ESP32 Smart Parking Monitor

An ESP32 controller for a small car park (4 slots by default) with automatic entrance and exit boom gates, a 16x2 LCD, and a live web dashboard hosted on Vercel that anyone can open from a phone.

[![CI](https://github.com/LabialDaryl/Parking_monitoring_system/actions/workflows/ci.yml/badge.svg)](https://github.com/LabialDaryl/Parking_monitoring_system/actions/workflows/ci.yml)

**What it does**

- Detects each slot with an IR sensor and never admits more cars than there are free spaces, even when two cars arrive back to back. Each admitted car "reserves" a space until it parks.
- Opens the entrance only when a space is available, opens the exit for anyone, and never closes a gate while its sensor sees a vehicle.
- Counts real entries (a slot actually filled) and real exits (a vehicle actually passed). Counters survive reboots and reset daily at midnight, Asia/Manila time.
- Keeps working with no Wi-Fi or internet. The cloud link is an add-on, not a dependency.
- Shows availability, slots, gates, today's statistics, an arrivals chart, recent activity and device health on the dashboard.
- Includes an interactive **3D lot view** (`/3d.html`): bays, parked cars, cars on their way in, and barrier arms that lift when the real gates open. You can rotate, zoom, and select a bay for details. Try it without hardware at `/3d.html?demo=1` (add `&slots=8` for a two-row lot).

---

## 1. Architecture

```text
 IR sensors, servos, LCD
        │   Core 1: gates, sensors, occupancy, LCD (never waits on the network)
        ▼
  ESP32 (Wi-Fi) ── Core 0 task: HTTPS POST, verified TLS, kept-alive connection
        │            • immediately on any change (coalesced to 1 s)
        │            • heartbeat every 60 s
        ▼
  POST /api/telemetry ──► Upstash Redis (latest state, last 500 events, 90 days of daily stats)
                                  ▲
  Browser ── GET /api/status (cached 5 s at Vercel's edge), /api/history, /api/events
```

Details and design decisions: [docs/DESIGN.md](docs/DESIGN.md). API reference: [docs/API.md](docs/API.md).

## 2. Repository layout

| Path | Contents |
| --- | --- |
| `SmartParkingMonitor/` | Firmware (Arduino IDE sketch folder and PlatformIO `src_dir`) |
| `SmartParkingMonitor/config.h` | Pins, timings, lot size, feature switches. **No secrets.** |
| `SmartParkingMonitor/secrets.example.h` | Template for your Wi-Fi and cloud credentials |
| `api/` | Vercel serverless functions: `telemetry`, `status`, `events`, `history`, `health` |
| `lib/` | Shared API code: validation, storage, HTTP helpers |
| `public/` | Dashboard (`index.html`) and 3D lot view (`3d.html`); static pages, no build step |
| `test/api/` | API tests (`npm test`) |
| `test/firmware/` | Firmware logic tests that run on your PC (`pio test -e native`) |
| `docs/` | Design, API reference, bench test checklist |

## 3. Setup

### 3.1 Deploy the dashboard and API (Vercel)

1. Push this repository to GitHub, then on [vercel.com](https://vercel.com): **Add New → Project →** import it. Keep Framework Preset **Other** and leave the build command empty.
2. **Settings → Environment Variables**: add `PARKING_API_KEY` with a long random value. Generate one with `openssl rand -hex 24`.
3. **Storage → Marketplace → Upstash Redis → Connect**. This adds `KV_REST_API_URL` and `KV_REST_API_TOKEN`. Production refuses to run without Redis, so this step is required.
4. **Redeploy**, then open `https://<your-app>.vercel.app/api/health`. It should return `"ok": true`.

Optional variables: `PARKING_API_KEY_NEXT` (for rotating the key, §6), `STALE_THRESHOLD_S` (default 150), `DEFAULT_DEVICE_ID` (default `lot-a`). See `.env.example`.

### 3.2 Configure and flash the firmware

1. Copy `SmartParkingMonitor/secrets.example.h` to `SmartParkingMonitor/secrets.h` and fill in:
   - your Wi-Fi name and password
   - `SECRET_TELEMETRY_URL`: `https://<your-app>.vercel.app/api/telemetry`
   - `SECRET_API_KEY`: the same value as `PARKING_API_KEY`

   `secrets.h` is git-ignored and never committed.
2. Build and flash with either toolchain:
   - **Arduino IDE:** board *ESP32 Dev Module* (esp32 core 2.0.14+ or 3.x). Install the libraries **ESP32Servo** and **LiquidCrystal I2C** (Frank de Brabander), open `SmartParkingMonitor.ino`, then Upload.
   - **PlatformIO:** `pio run -e esp32dev -t upload`, then `pio device monitor`.
3. The serial log should show `Ready in … ms - gates active`, then `Connected | IP …` and `[CLOUD] Synced (HTTP 200 …)`.

**Changing settings later, no reflash needed:** hold the **CONFIG button** (GPIO 4 to GND) while powering on. The ESP32 opens a Wi-Fi network called `ParkingSetup-<device id>`. Join it from a phone; the setup page opens automatically. Save, and it restarts. Gates keep working during setup. If you edit `secrets.h` and reflash instead, the new values replace the saved ones.

**Updating over Wi-Fi:** once on the network, the board appears in the Arduino IDE port list as `parking-<device id>` (password `SECRET_OTA_PASSWORD`). Gates pause during the ~20 s flash, so update while the lot is quiet.

## 4. Wiring

Full pin reference with per-component wiring, power budget and safe spare pins: [docs/PIN_CONFIGURATION.md](docs/PIN_CONFIGURATION.md).

> **Electrical safety**
> 1. Power both SG90 servos from a **separate 5 V supply (≥ 2 A)** and connect its GND to the ESP32 GND. Never power the servos from the ESP32's pins or USB. A 470–1000 µF capacitor across the servo supply prevents brownouts.
> 2. ESP32 inputs are **3.3 V only**. Power the IR modules from **3.3 V**, or add a level shifter if they must run at 5 V.

| Component | Pin | ESP32 | Notes |
| --- | --- | --- | --- |
| 16x2 I2C LCD (0x27 or 0x3F, auto-detected) | SDA / SCL | GPIO 21 / 22 | VCC 5 V, GND |
| Slot IR sensors 1–4 | OUT | GPIO 32, 33, 25, 26 | Active LOW; VCC 3.3 V |
| Entrance / exit IR sensor | OUT | GPIO 19 / 27 | Active LOW; VCC 3.3 V |
| Entrance / exit servo | Signal | GPIO 13 / 14 | VCC external 5 V, common GND |
| Config button | one side | GPIO 4 | Other side to GND (internal pull-up) |

To change the lot size, edit `NUM_SLOTS` and `SLOT_PINS` in `config.h`. The firmware, API and dashboard all follow.

## 5. Testing

| What | Command |
| --- | --- |
| API tests | `npm test` (Node 22+) |
| Firmware logic tests on your PC | `pio test -e native` |
| ESP32 build | `pio run -e esp32dev` |
| Bench tests on real hardware | [docs/BENCH_TEST.md](docs/BENCH_TEST.md) |

GitHub Actions runs all of these, plus a secret scan, on every push.

## 6. Operations

- **Cost:** designed for the free tiers. The ESP32 sends a heartbeat every 60 s plus an update on every change. `/api/status` is cached at Vercel's edge for 5 s, so many viewers cost the same as one. With dashboards open up to ~12 h/day, usage is roughly 330k of Vercel Hobby's 1M monthly invocations and roughly 410k of Upstash's 500K free monthly commands. For 24/7 viewing, switch Upstash to pay-as-you-go (about $1/month). Check both providers' usage pages after the first week.
- **Rotating the API key:**
  1. Set the new key as `PARKING_API_KEY_NEXT` and redeploy.
  2. Update the device through the setup portal.
  3. Once `/api/health` shows the device online, move the new key to `PARKING_API_KEY`, clear `_NEXT`, and redeploy.
- **Monitoring:** point an uptime monitor at `/api/health`. The dashboard's *Device health* panel shows signal, memory, uptime and the last restart reason. Repeated `brownout` restarts mean the servo power supply is too weak.

## 7. Troubleshooting

| Symptom | Likely cause | Fix |
| --- | --- | --- |
| `Push failed (HTTP 401)` | Device key differs from `PARKING_API_KEY` | Re-enter the key in the setup portal; redeploy after changing Vercel variables |
| `Push failed (HTTP -1)` repeatedly | No internet, wrong URL, or TLS failure | Check that the URL starts with `https://` and ends with `/api/telemetry`. If the certificate chain changed, see *TLS* in DESIGN.md |
| `uploads disabled` in the log | URL or key still a placeholder | Fill in `secrets.h` or use the setup portal |
| `/api/health` returns 503 `not_configured` | Redis not connected in production | Connect Upstash Redis and redeploy |
| Dashboard says *Device offline* | No push for 150 s | Check power, Wi-Fi and the serial log |
| LCD blank but gates work | LCD not found at 0x27/0x3F, or contrast too low | Check wiring; turn the contrast pot on the LCD backpack |
| Slot shows "flickering" fault | Sensor misaligned, or sunlight on an IR module | Re-aim it or shade it. The fault clears after a quiet minute |
| Random resets, `reset_reason: brownout` | Servos drawing current from the ESP32 rail | Use a separate 5 V supply with common ground and a bulk capacitor |

## Licence

MIT — see [LICENSE](LICENSE).
