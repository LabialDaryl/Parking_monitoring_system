> **Archived.** This was the original v1 plan (AP fallback, local web server, mDNS). It does not describe the current system - see ../DESIGN.md.

# ESP32 Smart Parking Monitoring System — Implementation Plan

## 1. Prompt Analysis & Requirements Summary

The target system is a production-quality Arduino-framework firmware for an **ESP32 DevKit** smart parking lot controller with 4 parking slots, automated entrance and exit boom gates, a simple 16x2 I2C LCD status display, and an offline-capable responsive web dashboard.

### Core Functional Requirements
- **Sensors (6x IR obstacle modules):**
  - 4x Slot sensors (`S1`–`S4`) act as the single source of truth for slot occupancy.
  - 2x Gate sensors (Entrance & Exit) trigger gate opening and keep gates open while a vehicle is present.
  - Configurable active logic level (`IR_ACTIVE_LEVEL = LOW` by default).
  - Non-blocking software debouncing: ~50–100 ms for gate sensors (`75 ms`), ~`500 ms` for slot sensors.
- **Actuators (2x SG90 Servos):**
  - Entrance gate opens (`90°`) when Entrance IR detects a car **and** `free_slots > 0`. If `free_slots == 0`, gate stays closed and LCD shows `"PARKING FULL"`.
  - Exit gate opens (`90°`) whenever Exit IR detects a car, regardless of occupancy.
  - Each gate implements a 5-state machine: `CLOSED`, `OPENING`, `OPEN`, `WAITING_TO_CLOSE`, `CLOSING`.
  - Smooth, non-blocking incremental servo stepping to minimize current spikes and mechanical slamming.
  - Configurable post-clear delay (`2000 ms` default); gate **must never close** while its IR sensor detects an object.
- **Display (16x2 I2C LCD at `0x27` — Simplified Layout):**
  - Startup self-test message, followed by Wi-Fi connection status and IP address.
  - Simple normal screen (padded to 16 chars per line, diff-updated to eliminate flicker):
    - When `free_slots > 0`:
      - Line 1: `"<N> free space"` (e.g., `"2 free space"` when 2 spaces are free)
      - Line 2: blank (keeps the physical display clean and easy to read at a glance; detailed per-slot status is shown on the web dashboard).
    - When `free_slots == 0`:
      - Line 1: `"PARKING FULL"`
      - Line 2: blank (or `"0 free space"` if desired; kept blank by default for simplicity).
  - Transient ~2 s banners: `"WELCOME"` on entrance open, `"THANK YOU"` on exit open, `"PARKING FULL"` on full-lot entry attempt.
- **Networking & Web Dashboard:**
  - STA mode connection with ~15 s timeout, automatic fallback to AP mode (`ParkingMonitor` / `12345678`).
  - Non-blocking Wi-Fi event logging and automatic reconnection handling in `loop()`.
  - Port 80 HTTP server (`GET /` serving self-contained `PROGMEM` HTML/CSS/JS, `GET /api/status` returning JSON).
  - Optional mDNS (`parking.local`).
- **Code & Reliability Standards:**
  - Zero `delay()` calls inside `loop()`; strictly `millis()`-based state machines and timers.
  - Both servos initialized closed (`0°`) at boot; avoid strapping/flash GPIOs (`0, 2, 6–12, 15`).
  - `115200` baud structured serial logging with timestamps (`[millis]`) for slot changes, gate events, and Wi-Fi events.
- **Deliverables:**
  1. Complete, compile-ready firmware.
  2. Wiring table matching the pin map.
  3. Library installation steps & ESP32 board configuration.
  4. Hardware & dashboard testing checklist.
  5. Troubleshooting guide.

---

## 2. Pin Map & Hardware Verification

| Function | ESP32 GPIO | Hardware Notes & Safety Check |
| --- | --- | --- |
| LCD SDA | `21` | Default ESP32 hardware I2C SDA. Safe. |
| LCD SCL | `22` | Default ESP32 hardware I2C SCL. Safe. |
| Slot 1 IR (`S1`) | `32` | ADC1 / general GPIO; no boot strapping conflict. Safe. |
| Slot 2 IR (`S2`) | `33` | ADC1 / general GPIO; no boot strapping conflict. Safe. |
| Slot 3 IR (`S3`) | `25` | Digital input works cleanly alongside Wi-Fi (`digitalRead` has no ADC2 conflict). Safe. |
| Slot 4 IR (`S4`) | `26` | Digital input works cleanly alongside Wi-Fi. Safe. |
| Entrance IR | `19` | VSPI MISO general GPIO; no strapping conflict. Safe. |
| Exit IR | `27` | General GPIO; no strapping conflict. Safe. |
| Entrance Servo | `13` | LEDC PWM capable; not in avoided list (`0, 2, 6–12, 15`). Safe. |
| Exit Servo | `14` | LEDC PWM capable; not in avoided list (`0, 2, 6–12, 15`). Safe. |

### Key Hardware Constraints to Document
1. **External 5 V Servo Supply + Common Ground:** SG90 stall/inrush current can exceed 500–700 mA per servo and cause ESP32 brownout resets if powered from the DevKit's 5 V pin or USB port. Servos must use an external 5 V supply (≥ 2 A recommended) with `GND` tied directly to ESP32 `GND`.
2. **IR Sensor Logic Voltage:** ESP32 GPIOs are **3.3 V only (not 5 V tolerant)**. Most LM393/FC-51 IR modules work reliably when powered from the ESP32 `3.3V` pin. If powered at 5 V, a voltage divider or level shifter on the sensor `OUT` pin is required.
3. **I2C Pull-ups & Address:** Standard `PCF8574` I2C LCD backpacks default to `0x27` (or occasionally `0x3F`). Expose `LCD_I2C_ADDR` as a top-level constant and power the LCD module at 5 V.

---

## 3. Architecture & Key Design Decisions

### 3.1 File Organization
To satisfy both **Arduino IDE** (which requires the `.ino` filename to match its parent folder) and **PlatformIO**, structure the repository as:
- `SmartParkingMonitor/SmartParkingMonitor.ino` — Complete, self-contained single-file firmware with a clearly sectioned layout and top-of-file configuration block.
- `platformio.ini` — Ready-to-use PlatformIO configuration (pointing `src_dir = SmartParkingMonitor`, pinning `ESP32Servo` and `LiquidCrystal_I2C`, `monitor_speed = 115200`).
- `README.md` — Deliverables 2–5: Wiring table, library versions & board settings, testing checklist, and troubleshooting guide.

### 3.2 Web Server Choice: Built-in `WebServer` vs `ESPAsyncWebServer`
We will use the **built-in ESP32 `WebServer`** (`#include <WebServer.h>`) rather than `ESPAsyncWebServer`:
- **Zero external HTTP/TCP library dependencies:** Ships directly with the Arduino-ESP32 core (compatible with both ESP32 core `2.0.x` and `3.x`, whereas `ESPAsyncWebServer` + `AsyncTCP` frequently hit breaking API changes across core versions).
- **Predictable memory & concurrency:** Local dashboard polling (1 request every 1.5 s returning ~250 bytes of JSON) executes in sub-millisecond time in `server.handleClient()`, keeping `loop()` responsive without heap fragmentation or async callback race conditions on shared state.

### 3.3 Software Debouncing (`DebouncedSensor`)
Each of the 6 IR sensors will be encapsulated in a `DebouncedSensor` struct:
- Fields: `pin`, `name`, `debounceMs`, `rawState`, `stableState`, `prevStableState`, `lastRawChangeMs`.
- `update(now)`: reads `digitalRead(pin)`. If raw differs from `rawState`, updates `rawState` and `lastRawChangeMs`. Once `now - lastRawChangeMs >= debounceMs`, promotes `rawState` to `stableState`.
- Helper methods: `isActive()` (`stableState == IR_ACTIVE_LEVEL`), `justActivated()`, `justCleared()`.
- **Boot initialization (`initSensors()`):** Seed `rawState` and `stableState` from initial `digitalRead()` during `setup()` so stationary cars already parked at boot are accurately reflected immediately without triggering false slot-change logs or bogus entry/exit counts.

### 3.4 Gate State Machine & Edge-Case Handling
Each gate (`GateController` struct) maintains:
- `state`: `GATE_CLOSED`, `GATE_OPENING`, `GATE_OPEN`, `WAITING_TO_CLOSE`, `CLOSING`
- `currentAngle`, `targetAngle`, `lastStepMs`, `clearDetectedMs`, `isEntrance`
- Dedicated `ESP32Servo` instance (explicitly allocating LEDC timers `0` and `1` via `ESP32PWM::allocateTimer()` in `setup()`).

#### Transition Rules & Safety Edge Cases
1. **`GATE_CLOSED` -> `GATE_OPENING`:**
   - **Entrance:** Triggers when Entrance IR `isActive()` **and** `freeSlots > 0`. Increments `totalEntries`, triggers 2 s `"WELCOME"` LCD banner, logs event.
   - **Entrance (Lot Full):** If Entrance IR `justActivated()` while `freeSlots == 0`, keep gate `GATE_CLOSED`, trigger `"PARKING FULL"` banner on LCD, and log denied entry.
   - **Exit:** Triggers whenever Exit IR `isActive()`. Increments `totalExits`, triggers 2 s `"THANK YOU"` LCD banner, logs event.
2. **`GATE_OPENING` -> `GATE_OPEN`:**
   - Steps `currentAngle` toward `GATE_OPEN_ANGLE` (`90°`) by `SERVO_STEP_DEG` (`2°`) every `SERVO_STEP_INTERVAL_MS` (`15 ms`).
3. **`GATE_OPEN` -> `GATE_WAITING_TO_CLOSE`:**
   - Remains `GATE_OPEN` indefinitely as long as the gate IR sensor `isActive()`.
   - When IR clears (`!isActive()`), captures `clearDetectedMs = now` and enters `GATE_WAITING_TO_CLOSE`.
4. **`GATE_WAITING_TO_CLOSE`:**
   - **Safety check:** If IR becomes active again (`isActive()`), immediately return to `GATE_OPEN` (canceling close countdown, no duplicate entry/exit increment).
   - If `now - clearDetectedMs >= GATE_CLOSE_DELAY_MS` (`2000 ms`), transition to `GATE_CLOSING`.
5. **`GATE_CLOSING`:**
   - **Anti-crush safety check:** If IR becomes active again while closing, immediately reverse to `GATE_OPENING` (re-opens without double-counting `entries`/`exits`).
   - Otherwise steps `currentAngle` toward `GATE_CLOSED_ANGLE` (`0°`) every `SERVO_STEP_INTERVAL_MS`. Reaches `GATE_CLOSED` at `0°`.

### 3.5 Occupancy & Counters
- `slotOccupied[4]` updated every loop from the 4 debounced slot sensors (`500 ms` debounce).
- `occupiedSlots` recomputed directly from `slotOccupied[0..3]`; `freeSlots = NUM_SLOTS - occupiedSlots`.
- Every confirmed slot state transition (`FREE -> OCCUPIED` or `OCCUPIED -> FREE`) is logged via Serial with timestamp and current occupancy summary.
- `totalEntries` and `totalExits` (`uint32_t`) track cumulative gate openings since boot.

### 3.6 Flicker-Free 16x2 I2C LCD Manager (Simplified Display)
- **Startup sequence:**
  1. `Wire.begin(PIN_LCD_SDA, PIN_LCD_SCL)` -> `lcd.init()` -> `lcd.backlight()`.
  2. Self-test screen: `"Smart Parking   "` / `"Self-test: OK   "`.
  3. Wi-Fi connecting progress, then connected STA IP or AP fallback SSID (`ParkingMonitor`) + IP (`192.168.4.1`) shown for ~2.5 s before entering normal display loop.
- **Display priority:**
  1. **Transient Banner** (active for `LCD_BANNER_DURATION_MS = 2000 ms`):
     - Entrance opens: Line 1 `"WELCOME"` / Line 2 `""`
     - Exit opens: Line 1 `"THANK YOU"` / Line 2 `""`
     - Full-lot entry attempt: Line 1 `"PARKING FULL"` / Line 2 `""`
  2. **Normal Screen** (default, ultra-simple):
     - When `freeSlots > 0`:
       - Line 1: `"<N> free space"` (e.g., `"2 free space"` when 2 slots are free, `"4 free space"` when empty)
       - Line 2: `""` (16 spaces)
     - When `freeSlots == 0`:
       - Line 1: `"PARKING FULL"`
       - Line 2: `""` (16 spaces)
- **Zero-flicker rendering:** `renderLcdLines(line0, line1)` formats both rows into fixed `char[17]` space-padded buffers (`"%-16s"`) and compares against `cachedLine0` / `cachedLine1`, writing to I2C only when a row's content actually changes.

### 3.7 Wi-Fi, AP Fallback, mDNS, and Web Dashboard
- **Startup Wi-Fi flow (`initWiFi()`):**
  - Register `WiFi.onEvent()` callback to log connect/disconnect/IP-assigned/AP-client events cleanly.
  - Attempt STA mode (`WiFi.mode(WIFI_STA)`, `WiFi.setAutoReconnect(true)`), polling up to `WIFI_CONNECT_TIMEOUT_MS` (`15000 ms`) with `yield()` / non-blocking wait while updating the LCD.
  - If STA fails to obtain an IP within 15 s, switch to `WIFI_AP` (`ParkingMonitor` / `12345678`) at `192.168.4.1`, and display AP credentials/IP on LCD.
- **Non-blocking `loop()` Wi-Fi supervision (`handleWiFi()`):**
  - If operating in STA mode and `WiFi.status() != WL_CONNECTED`, attempt `WiFi.reconnect()` on a non-blocking `WIFI_RECONNECT_INTERVAL_MS` (`15000 ms`) interval without disturbing sensor/servo execution.
  - Note: When operating in AP fallback mode, stay in pure `WIFI_AP` so connected dashboard clients are not dropped by background STA channel scans.
- **mDNS:** Start `MDNS.begin("parking")` (`http://parking.local`) and register `_http._tcp` on port 80.
- **HTTP Endpoints:**
  - `GET /`: Serves `INDEX_HTML` from `PROGMEM` (`send_P`), zero external assets/CDNs.
  - `GET /api/status`: Builds exact JSON payload using a fixed `char` buffer (`snprintf`) to avoid `String` heap fragmentation:
    ```json
    {"total":4,"free":2,"occupied":2,"full":false,"slots":[{"id":1,"occupied":true},{"id":2,"occupied":false},{"id":3,"occupied":true},{"id":4,"occupied":false}],"entrance_gate":"closed","exit_gate":"open","entries":12,"exits":10,"uptime_s":3600,"rssi":-60}
    ```
    *(Sets `rssi` to `WiFi.RSSI()` in STA mode, or `0` in AP mode.)*
- **Web Dashboard Features (in `PROGMEM` HTML/CSS/JS):**
  - CSS variables supporting automatic light/dark (`prefers-color-scheme`) plus clean contrast.
  - Header with connection pill & `"Disconnected"` warning banner when `fetch('/api/status')` fails or times out (`AbortController`, 1.2 s timeout, 1.5 s polling interval).
  - Prominent hero status: `"Free slots: X / 4"` + red `"PARKING FULL"` banner when `full === true`.
  - 4 responsive slot cards (green for free, red for occupied).
  - Entrance & Exit gate cards displaying live state (`closed`, `opening`, `open`, `waiting_to_close`, `closing`).
  - Metrics strip: Entries, Exits, Wi-Fi RSSI (dBm / AP indicator), formatted Uptime.

---

## 4. Implementation Steps

1. **Create Configuration & Project Scaffolding**
   - Create `SmartParkingMonitor/SmartParkingMonitor.ino` with top-level `#define` / `constexpr` configuration section (pins, `IR_ACTIVE_LEVEL`, debounce durations, servo angles & step timing, close delay, `LCD_I2C_ADDR`, Wi-Fi STA & AP credentials, mDNS hostname).
   - Create `platformio.ini` targeting `esp32dev` (`framework = arduino`) with library dependencies pinned.
2. **Implement Sensor Debounce & Occupancy Module**
   - Add `DebouncedSensor` struct, boot-time seeding, `updateSensors()`, occupancy calculation, and Serial logging on state change.
3. **Implement Gate State Machine & Smooth Servo Driver**
   - Add `GateState` enum, `GateController` struct, LEDC timer allocation, boot initialization at `0°`, smooth stepping, anti-crush reopen, and Serial logging.
4. **Implement Simplified Flicker-Free LCD Manager**
   - Add `initLcd()`, startup self-test, Wi-Fi status display, transient 2 s banners (`WELCOME`, `THANK YOU`, `PARKING FULL`), simple `<N> free space` / `PARKING FULL` normal view, and 16-char diff-checked rendering.
5. **Implement Wi-Fi, mDNS, WebServer & PROGMEM Dashboard**
   - Add `initWiFi()`, `handleWiFi()`, `MDNS` setup, `handleApiStatus()`, `handleRoot()`, and complete offline-ready responsive HTML/CSS/JS in `PROGMEM`.
6. **Write Documentation Deliverables (`README.md`)**
   - Complete wiring table (including 5 V external servo power + common ground and 3.3 V IR sensor note).
   - Library installation instructions (`ESP32Servo`, `LiquidCrystal_I2C`) for Arduino IDE & PlatformIO, plus board settings (`ESP32 Dev Module`, core `2.0.x` / `3.x`, 115200 baud).
   - Step-by-step testing checklist (IR sensors, servos, LCD, web dashboard, full-lot rejection).
   - Troubleshooting section (blank LCD / I2C address, servo brownout resets, reversed IR logic, Wi-Fi AP fallback).
7. **Verification**
   - Review all pin assignments against forbidden list (`0, 2, 6–12, 15`), verify zero `delay()` in `loop()`, verify exact JSON schema and 16-char padded LCD lines (`<N> free space`, `PARKING FULL`, `WELCOME`, `THANK YOU`), and run a compile check if `arduino-cli` or `pio` is available in the environment.
