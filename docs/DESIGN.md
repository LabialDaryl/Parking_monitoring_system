# Design

This document describes the system as built (firmware v2.0.0). It replaces the original `implementation_plan.md`, which described an access-point fallback, local web server and mDNS dashboard. Those were never built; the old file is kept in `docs/archive/` for reference only.

## Goals

- **Safety first:** a gate never moves toward closed while its beam is blocked, and the gates work from power-on with no network.
- **Never over-admit:** the lot cannot accept more cars than it has free slots.
- **Honest numbers:** entries and exits are counted from evidence (a slot filled; a vehicle passed), not from sensor triggers.
- **Cheap to run:** fits the Vercel Hobby and Upstash free tiers.
- **Maintainable:** pure logic is separated from hardware and unit-tested on a PC.

## Firmware structure

| Module | Role | Hardware-free? |
| --- | --- | --- |
| `debounce.h` | Software debouncer for all 6 IR inputs | yes (tested) |
| `gate_logic.*` | 5-state gate machine, passage detection, blocked-beam fault | yes (tested) |
| `occupancy.*` | Slot state, in-transit reservations, flap detection, counters | yes (tested) |
| `display.*` | LCD auto-detect, diff updates, banners | no |
| `net.*` | Wi-Fi state machine, SNTP, ArduinoOTA | no |
| `storage.*` | NVS settings and counters | no |
| `portal.*` | Setup access point and web form | no |
| `cloud.*` | Core 0 upload task, event ring buffer, JSON | no |
| `SmartParkingMonitor.ino` | Wiring of the above in `setup()` and `loop()` | no |

### Boot order

Servos (closed), then sensors, then LCD, then storage, then the setup portal *or* Wi-Fi and cloud. The gates are controllable within milliseconds of power-on. Nothing in `setup()` waits for the network, and there is no `delay()` in `loop()`.

### Gate state machine

```text
CLOSED --beam && allowed--> OPENING --at open angle--> OPEN
OPEN --beam clears--> WAITING_TO_CLOSE --2 s--> CLOSING --at closed angle--> CLOSED
WAITING_TO_CLOSE --beam--> OPEN            CLOSING --beam--> OPENING (anti-crush)
```

- *Allowed* at the entrance means `available > 0`; at the exit it is always true.
- A **passage** is a beam block of at least 400 ms that clears after the gate had fully opened during that block.
- A beam blocked for more than 3 minutes raises an `*_ir_blocked` fault. This is informational only: the gate stays open, which is the safe state.

### Occupancy and the in-transit reservation

Slot sensors are the single source of truth for which slots are occupied. Because a car takes time to drive from the gate to a slot, every admission creates a **reservation**:

- `available = free − in_transit`, and the entrance opens only when `available > 0`.
- When a slot changes from free to occupied and a reservation exists, the oldest reservation is released and an **entry is confirmed**.
- A reservation not used within 90 s expires (`entry_abandoned`).
- Known limit: a car moving between slots while a reservation is open consumes that reservation. The timeout bounds this, and the lot still never over-admits.

A single beam per gate cannot tell direction. A second beam per gate would make passage counting exact; the gate logic is ready for it (see the plan's open decisions).

### Persistence

- **Settings** live in NVS. `secrets.h` seeds them, and a fingerprint of `secrets.h` re-seeds when you reflash with changed values. Otherwise changes made in the setup portal persist.
- **Counters** are one versioned blob, saved at most every 60 s and only when changed: about 1,440 writes a day at most, well within NVS wear-levelling for years.

### Concurrency

Core 1 runs `loop()`. Core 0 runs the upload task. They share exactly two things, both guarded by one spinlock that only ever wraps plain memory copies:

1. the latest `TelemetrySnapshot`
2. an event ring buffer (32 entries; the oldest is dropped when full, and the drop is counted and reported)

Driver calls such as `WiFi.RSSI()` are made *before* entering the lock. Upload results flow back through a FreeRTOS queue, which is used only for logging.

### Networking

- **Wi-Fi:** auto-reconnect is off. `Net::update()` is the only reconnect owner: exponential backoff from 2 s to 60 s with ±20% jitter, and a full driver reset after 10 consecutive failures.
- **TLS:** the server certificate is verified against `ca_bundle.h`. It holds ISRG Root X1/X2 (Let's Encrypt, which Vercel documents) and GTS Root R1/R4 (Google Trust Services, observed on `*.vercel.app`). If uploads fail after Vercel changes CA, check the chain with `openssl s_client -connect <app>.vercel.app:443 -showcerts` and add the new root. `CLOUD_TLS_INSECURE_DEBUG` exists for diagnosis only.
- **Keep-alive:** one `WiFiClientSecure`/`HTTPClient` pair is reused, so TLS handshakes are rare. After 3 consecutive failures the session is reset.
- **Push policy:** an immediate push when anything the dashboard shows changes (coalesced to 1 s), plus a heartbeat every 60 s. Failed pushes retry with backoff of 1 s to 30 s.
- **Ordering:** each boot has a random `boot_id`, and pushes carry an increasing `seq`. The server rejects an older or duplicate `seq` from the same boot with 409, which the device treats as delivered.

### Reliability

- Task watchdog (30 s) on both `loop()` and the upload task. OTA flashing feeds it from the progress callback.
- Telemetry reports the reset reason, free and minimum heap, both tasks' stack high-water marks, Wi-Fi reconnects and dropped events.
- Uptime uses the 64-bit `esp_timer_get_time()`, so it never wraps. Interval timing uses wrap-safe unsigned subtraction on `millis()`, and unit tests cover the 2³² boundary.

## Backend

| Key | Type | Contents |
| --- | --- | --- |
| `parking:{device}:latest` | string | Last accepted state, plus `updated_at_ms` |
| `parking:{device}:events` | list | Last 500 events, newest first |
| `parking:{device}:day:{YYYY-MM-DD}` | hash, 90-day TTL | Daily totals (from the device's "today" counters), hourly occupancy `occ_HH`, hourly arrivals `arr_HH` |

- **Redis commands per push:** a heartbeat costs one (`SET … GET` both stores and returns the previous value for the ordering check). A push carrying events adds one pipeline (`LPUSH`, `LTRIM`, `HSET`, `EXPIRE`, plus `HINCRBY` per hour with arrivals).
- **Caching:** `/api/status` and `/api/events` set `s-maxage=5`; `/api/history` sets `s-maxage=60`. Vercel's CDN serves cached copies to all viewers and strips `s-maxage` before responses reach browsers.
- **Storage fallback:** production without Redis returns 503 `storage_not_configured`. The in-memory store is used only in development and preview.

## Dashboard

- One static page with no framework. It polls `/api/status` every 5 s while visible and stops completely when the tab is hidden.
- On errors it backs off (5, 10, 20, then 60 s) with a visible countdown and a retry button.
- The slot grid is built from `total` and updated in place. Slot state shows an icon and text as well as colour, and the availability number sits in an `aria-live` region.
- The arrivals chart is inline SVG with a single series, a hover tooltip, and a table view.
- Activity loads only when the device state changes.
- Kiosk view: `/?kiosk=1`.
