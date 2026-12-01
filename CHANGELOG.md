# Changelog

## 2.1.0 — 2026-11-30

### Added
- Interactive 3D lot view at `/3d.html`, linked from the dashboard:
  - live bays, parked cars, and cars on their way in shown as amber outlines
  - barrier arms that lift and lower with the real gates, with gate lamps and per-bay sensor lights
  - a parking-guidance sign with LED free-space count
  - rotate, zoom and pan; camera presets; select a bay to see how long it has been free or taken
  - keyboard support and reduced-motion support
- Built with CSS 3D transforms, with no library to download, so it runs on any phone.
- Demo mode: `/3d.html?demo=1` (optionally `&slots=N`).
- Vehicle route animations in the 3D view:
  - admitted cars drive in through the entrance and wait on the lane
  - they then park in the bay whose sensor confirms them
  - departing cars reverse out and leave through the exit
  - gate arms lift for passing cars, then return to the real gate state
- Animation safeguards: at most 4 moving cars at once, nothing replayed on first load, and no motion when the viewer has reduced motion switched on.
- `docs/PIN_CONFIGURATION.md`: full pin, wiring and power reference.

## 2.0.0 — 2026-11-30

The complete remediation of the code review findings. See `docs/DESIGN.md`.

### Security
- Credentials moved out of the source into a git-ignored `secrets.h` (template: `secrets.example.h`), then into NVS with an on-device setup portal.
- The server's TLS certificate is now verified (Let's Encrypt and Google Trust Services roots); `setInsecure()` is gone.
- API key rotation through `PARKING_API_KEY_NEXT`. Internal errors are no longer returned to clients.
- Secret scanning (gitleaks) in CI and a `.gitleaks.toml` config.

### Firmware
- Fixed: `WiFi.RSSI()` was called inside a critical section.
- Fixed: gates were unresponsive for up to ~18 s at boot. They are now live within milliseconds.
- Fixed: two cars could be admitted for one free slot. Added in-transit reservations (`available = free − in transit`).
- Entries are counted when a slot actually fills; exits when a vehicle actually passes. Denied and abandoned entries are counted too.
- Counters persist in flash and roll over daily at midnight (Asia/Manila).
- Single Wi-Fi reconnect owner with exponential backoff and jitter; handles the `LOST_IP` event.
- Kept-alive HTTPS; 60 s heartbeat plus immediate change pushes; an offline event queue; `boot_id`/`seq` ordering.
- Faults: blocked gate beam, flickering slot sensor, missing LCD, storage error.
- Task watchdog, reset-reason/heap/stack telemetry, 64-bit uptime, LCD auto-detection (0x27/0x3F), ArduinoOTA, setup portal.
- Code split into modules; gate, debounce and occupancy logic are unit-tested on a PC.
- `NUM_SLOTS` now drives the firmware, API and dashboard.

### API
- Strict validation (v2 payload, with v1 still accepted), a 4 KB body limit, and 409 on stale sequences.
- New endpoints: `/api/events`, `/api/history`, `/api/health`.
- Edge caching on read endpoints. Production refuses to run without Redis.
- Node pinned to 24.x.

### Dashboard
- Polls every 5 s only while visible, with backoff and a retry countdown, and updates the DOM in place.
- New: available-vs-free with cars in transit, today's statistics, an arrivals-per-hour chart with a table view, an activity feed, a device health panel, a fault banner, and kiosk mode.
- Accessibility: icons and text as well as colour, an `aria-live` availability figure, and readable dark mode.

### Tooling and docs
- `platformio.ini` fixed (`lib_deps` was in the wrong section) and gained a `native` test environment.
- GitHub Actions CI: secret scan, API tests, firmware unit tests, PlatformIO and Arduino CLI builds.
- README rewritten; added DESIGN, API, BENCH_TEST, CHANGELOG and LICENSE. The stale implementation plan moved to `docs/archive/`.

## 1.0.0
- Initial release.
