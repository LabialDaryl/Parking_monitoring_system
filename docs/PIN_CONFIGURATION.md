# Pin Configuration

Pin assignments, power and wiring for every component of the ESP32 Smart Parking Monitor (firmware v2.0.0, ESP32 DevKit / ESP32-WROOM-32).

All pins are defined in [`SmartParkingMonitor/config.h`](../SmartParkingMonitor/config.h). That file is the single source of truth; if this document and `config.h` ever disagree, `config.h` wins.

---

## 1. Quick reference

| GPIO | Component | Direction | Signal | Firmware constant |
| --- | --- | --- | --- | --- |
| **21** | LCD (I2C) | Bidirectional | SDA | `PIN_LCD_SDA` |
| **22** | LCD (I2C) | Output | SCL | `PIN_LCD_SCL` |
| **32** | Slot 1 IR sensor | Input | Digital, active LOW | `SLOT_PINS[0]` |
| **33** | Slot 2 IR sensor | Input | Digital, active LOW | `SLOT_PINS[1]` |
| **25** | Slot 3 IR sensor | Input | Digital, active LOW | `SLOT_PINS[2]` |
| **26** | Slot 4 IR sensor | Input | Digital, active LOW | `SLOT_PINS[3]` |
| **19** | Entrance gate IR sensor | Input | Digital, active LOW | `PIN_IR_ENTRANCE` |
| **27** | Exit gate IR sensor | Input | Digital, active LOW | `PIN_IR_EXIT` |
| **13** | Entrance gate servo | Output | 50 Hz PWM | `PIN_SERVO_ENTRANCE` |
| **14** | Exit gate servo | Output | 50 Hz PWM | `PIN_SERVO_EXIT` |
| **4** | CONFIG button | Input (internal pull-up) | LOW = pressed | `PIN_CONFIG_BUTTON` |
| 1 / 3 | USB serial (TX0 / RX0) | — | 115200 baud log | reserved, do not use |

---

## 2. Components

### 2.1 16x2 I2C LCD (PCF8574 backpack)

| LCD backpack pin | Connect to | Notes |
| --- | --- | --- |
| GND | ESP32 GND | |
| VCC | ESP32 **5V** (VIN) | The backlight and most 16x2 panels need 5 V |
| SDA | **GPIO 21** | Hardware I2C data |
| SCL | **GPIO 22** | Hardware I2C clock |

- **I2C address:** auto-detected at boot. The firmware tries `0x27`, then `0x3F` (`LCD_ADDR_PRIMARY` / `LCD_ADDR_ALTERNATE`). If neither answers, the controller keeps running without the LCD and raises the `lcd_missing` fault.
- **Contrast:** if the screen lights but shows nothing (or only blocks), turn the blue potentiometer on the backpack.
- ⚠️ **5 V pull-ups:** many PCF8574 backpacks pull SDA and SCL up to their own VCC (5 V), but ESP32 pins are rated for 3.3 V. It usually works in practice, but for a long-running installation either:
  - fit a 2-channel I2C level shifter (5 V on the LCD side, 3.3 V on the ESP32 side), or
  - remove the backpack's pull-up resistors (the ESP32's internal pull-ups are then used).

### 2.2 IR obstacle sensors (FC-51 / LM393 type) — 6 in total

| Sensor pin | Connect to | Notes |
| --- | --- | --- |
| VCC | ESP32 **3V3** | Keeps the OUT signal at a safe 3.3 V |
| GND | ESP32 GND | |
| OUT | GPIO from the table below | |

| Sensor | GPIO | Purpose | Debounce |
| --- | --- | --- | --- |
| Slot 1 | 32 | Is slot 1 occupied? | 500 ms |
| Slot 2 | 33 | Is slot 2 occupied? | 500 ms |
| Slot 3 | 25 | Is slot 3 occupied? | 500 ms |
| Slot 4 | 26 | Is slot 4 occupied? | 500 ms |
| Entrance | 19 | Vehicle at the entrance boom | 75 ms |
| Exit | 27 | Vehicle at the exit boom | 75 ms |

- **Logic:** OUT goes **LOW** when an object is detected (`IR_ACTIVE_LEVEL = 0`). If your modules are the opposite, set `IR_ACTIVE_LEVEL = 1`.
- **Pull-up:** FC-51 boards have their own pull-up, so pins use plain `INPUT`. For open-collector sensors without one, set `IR_USE_PULLUP = true`.
- **Range:** about 2–30 cm, set with the module's potentiometer. Adjust each sensor so it triggers on the model car but not on the floor or wall behind it. The on-board LED lights when it detects.
- **Placement:**
  - *Slot sensors:* mounted at the back or side of each bay, aimed where a parked car sits.
  - *Gate sensors:* directly under or beside each boom, so a car under the boom always blocks the beam. This is what stops the gate from closing on a car.
- Keep sensors out of direct sunlight; infrared from the sun causes false triggers and the `slot_N_flapping` fault.
- **5 V-only sensors:** put a voltage divider (e.g. 10 kΩ / 20 kΩ) or a level shifter on OUT. Never connect a 5 V signal straight to an ESP32 pin.

### 2.3 SG90 servos (boom gates) — 2 in total

| Servo wire | Colour (typical) | Connect to |
| --- | --- | --- |
| GND | Brown | External 5 V supply **–**, also tied to ESP32 GND |
| VCC | Red | External 5 V supply **+** |
| Signal | Orange / yellow | **GPIO 13** (entrance) or **GPIO 14** (exit) |

| Setting | Value | Constant |
| --- | --- | --- |
| PWM frequency | 50 Hz (LEDC timers 0 and 1) | `setPeriodHertz(50)` |
| Pulse range | 500–2400 µs | `SERVO_MIN_PULSE_US`, `SERVO_MAX_PULSE_US` |
| Closed angle | 0° | `ENTRANCE_CLOSED_ANGLE`, `EXIT_CLOSED_ANGLE` |
| Open angle | 90° | `ENTRANCE_OPEN_ANGLE`, `EXIT_OPEN_ANGLE` |
| Motion | 2° every 15 ms (about 0.7 s to open) | `SERVO_STEP_DEG`, `SERVO_STEP_INTERVAL_MS` |
| Close delay | 2 s after the beam clears | `GATE_CLOSE_DELAY_MS` |

- ⚠️ **Never power servos from the ESP32.** Each SG90 can briefly draw several hundred mA when starting or stalled, and both gates may move at once. Use a separate **5 V, ≥ 2 A** supply.
- **Common ground is mandatory:** connect the servo supply's GND to the ESP32 GND, or the signal has no reference and the servo jitters.
- Add a **470–1000 µF electrolytic capacitor** across the servo supply's + and – near the servos to absorb current spikes.
- If the boom arm points the wrong way when closed, adjust the angle constants in `config.h`, not the wiring.

### 2.4 CONFIG button (setup mode)

| Button side | Connect to |
| --- | --- |
| One leg | **GPIO 4** |
| Other leg | GND |

No resistor is needed; the firmware enables the internal pull-up. **Hold the button while powering on** to start the setup portal (Wi-Fi network `ParkingSetup-<device id>`). Pressing it during normal operation does nothing.

---

## 3. Power

```text
  USB 5 V (or 5 V adapter) ──► ESP32 DevKit ──► 3V3 pin ──► 6 × IR sensor VCC
                                        └──► 5V/VIN pin ──► LCD VCC

  Separate 5 V ≥ 2 A supply ──► Servo VCC (both)
            │                      ║ 470–1000 µF capacitor across + / –
            └──── GND ─────────────╫────► ESP32 GND  (common ground)
```

| Rail | Feeds | Approximate load |
| --- | --- | --- |
| ESP32 3V3 (on-board regulator) | ESP32 itself + 6 IR sensors | ESP32 up to a few hundred mA during Wi-Fi bursts, plus roughly 10–20 mA per sensor |
| ESP32 5V / VIN | LCD with backlight | Tens of mA |
| External 5 V | 2 × SG90 | Up to roughly 0.5–0.7 A per servo when starting or stalled; budget ≥ 2 A |

Repeated `reset_reason: brownout` on the dashboard's *Device health* panel means a supply is too weak, almost always the servos sharing the ESP32's power.

---

## 4. Wiring diagram

```text
                          ┌─────────────────────────┐
     LCD SDA ─────────────┤ GPIO21           GPIO13 ├──── Entrance servo signal
     LCD SCL ─────────────┤ GPIO22           GPIO14 ├──── Exit servo signal
                          │                         │
  Slot 1 IR OUT ──────────┤ GPIO32           GPIO19 ├──── Entrance IR OUT
  Slot 2 IR OUT ──────────┤ GPIO33           GPIO27 ├──── Exit IR OUT
  Slot 3 IR OUT ──────────┤ GPIO25                  │
  Slot 4 IR OUT ──────────┤ GPIO26           GPIO4  ├──── CONFIG button ── GND
                          │                         │
   IR sensors VCC ────────┤ 3V3              5V/VIN ├──── LCD VCC
   All grounds ───────────┤ GND   ESP32 DevKit      │
                          └─────────────────────────┘
   Servo VCC ◄── external 5 V ≥ 2 A (+)      external supply (–) ──► ESP32 GND
```

---

## 5. Why these pins (and which to avoid)

The firmware refuses to compile if a pin in `config.h` is unsafe (`static_assert` checks in `config.h`).

| GPIO | Status | Reason |
| --- | --- | --- |
| 0, 2, 5, 12, 15 | ❌ Avoid | Boot "strapping" pins; a sensor or servo here can stop the board booting or flashing |
| 6–11 | ❌ Never | Connected to the on-board flash chip |
| 1, 3 | ❌ Avoid | USB serial (upload and log) |
| 34, 35, 36, 39 | ⚠️ Input only | No output and no internal pull-up; fine for sensors that have their own pull-up |
| 4, 13, 14, 25, 26, 27 | ✅ Used | ADC2 pins: analog reads don't work while Wi-Fi is on, but **digital** use (as here) is unaffected |
| 16, 17, 18, 23 | ✅ Free | Good choices for extra sensors or outputs |

### Spare pins for expansion

| Addition | Suggested GPIO |
| --- | --- |
| Second beam at the entrance (direction-aware counting) | 16 |
| Second beam at the exit | 17 |
| Status LED / buzzer | 18, 23 |
| Extra slot sensors (with their own pull-up) | 34, 35, 36, 39 |

## 6. Changing the lot size or pins

1. Edit `NUM_SLOTS` and the `SLOT_PINS` list in `config.h`. They must have the same number of entries; up to 16 slots are supported.
2. Change any other `PIN_…` constant if needed.
3. Rebuild. Unsafe pins fail the build with a clear message.
4. Update this document.

The server and dashboard adapt automatically to the new slot count.
