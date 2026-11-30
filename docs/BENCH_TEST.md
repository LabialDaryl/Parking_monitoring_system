# Bench test checklist

Run on real hardware before each release. Record the results in the table at the end.

**Setup:** ESP32 with all 6 IR sensors, both servos on an external 5 V supply, the LCD, the serial monitor at 115200, and the dashboard open on a phone using mobile data.

| # | Test | Steps | Pass criteria |
| --- | --- | --- | --- |
| 1 | Gates live at boot | Router off. Power-cycle; within 1 s, block the entrance beam | Entrance opens; log shows `Ready in … ms` < 1000 |
| 2 | No over-admission | Cover 3 slots. Block the entrance (car A), let it close, then block it again (car B) before uncovering slot 4 | A admitted, B refused with `PARKING FULL`; 50/50 trials |
| 3 | Reservation release | After test 2, cover slot 4 | `Confirmed in slot 4`, entries +1, in-transit 0 |
| 4 | Reservation timeout | Admit a car, cover no slot, wait 90 s | `Reservation expired`, abandoned +1, availability restored |
| 5 | Reverse-away not counted | Block the entrance until the gate opens, then clear without filling a slot | Entries unchanged; reservation expires (test 4) |
| 6 | Exit passage | Block the exit beam ≥ 0.5 s after the gate opens, then clear | Exits +1. A < 0.4 s flicker does not count |
| 7 | Never close on a vehicle | Hold the exit beam blocked for 60 s | Gate stays open |
| 8 | Anti-crush | Block the beam while the gate is closing | Gate reverses at once; no extra count |
| 9 | Blocked-beam fault | Hold a beam blocked for 3+ minutes | `*_ir_blocked` fault on LCD (`! CHECK SENSORS`) and dashboard; clears when unblocked |
| 10 | Flicker fault | Toggle one slot sensor rapidly for 20 s | `slot_N_flapping` fault; clears after a quiet minute |
| 11 | Counters survive reboot | Note counters, wait 60 s, power-cycle | Same counters after boot |
| 12 | Wi-Fi outage | Router off for 10 min with activity, then on | No resets; backoff in log; queued events appear on the dashboard after reconnect |
| 13 | Wi-Fi flapping | Router off and on 20 times | Reconnects every time; no resets |
| 14 | TLS verification | Point the URL at a self-signed HTTPS host | Pushes fail; nothing is sent in clear text |
| 15 | Dashboard latency | Cover a slot while watching the dashboard | Updates within 6 s |
| 16 | Device offline | Unplug the ESP32 | Dashboard shows *Device offline* within ~150 s |
| 17 | Hidden tab | Hide the dashboard tab for 5 min (DevTools → Network) | Zero `/api/status` requests while hidden |
| 18 | Setup portal | Hold CONFIG at boot; change the device id from a phone | AP appears; settings saved; reboots into normal mode; gates work throughout |
| 19 | OTA | Upload from the Arduino IDE network port | Update succeeds; no watchdog reset |
| 20 | Soak | Run 7 days with normal use | No unplanned resets; `heap_min` stable; stack HWM > 1 KB on both tasks |

| Release | Date | Tester | Failed tests / notes |
| --- | --- | --- | --- |
| | | | |
