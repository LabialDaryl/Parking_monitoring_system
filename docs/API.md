# API reference

Base URL: `https://<your-app>.vercel.app`. All responses are JSON. Errors look like `{ "error": "<code>" }`, and never include internal details.

## POST /api/telemetry

Device push. **Auth:** `X-API-Key: <key>` or `Authorization: Bearer <key>`. The key must equal `PARKING_API_KEY` or `PARKING_API_KEY_NEXT`. **Body limit:** 4 KB.

Payload v2 (current firmware):

```json
{
  "v": 2, "device_id": "lot-a", "boot_id": "9f3c01ab", "seq": 42, "fw": "2.0.0",
  "ts": 1796012933, "uptime_s": 12345,
  "total": 4, "free": 2, "available": 1, "in_transit": 1,
  "slots": [{"id":1,"occupied":true},{"id":2,"occupied":false},{"id":3,"occupied":true},{"id":4,"occupied":false}],
  "entrance_gate": "waiting_to_close", "exit_gate": "closed",
  "counters": {"entries":10,"exits":9,"denied":0,"abandoned":0,"entrance_triggers":11,"exit_triggers":9,
               "day":20261130,"entries_today":3,"exits_today":2,"denied_today":0,"peak_occupied_today":3},
  "health": {"rssi":-61,"heap_free":180000,"heap_min":150000,"stack_hwm_loop":3000,"stack_hwm_cloud":2100,
             "reset_reason":"poweron","wifi_reconnects":0,"events_dropped":0},
  "faults": ["slot_3_flapping"],
  "events": [{"t":0,"up":12010,"type":"entry_confirmed","slot":3}]
}
```

### Validation rules

| Field | Rule |
| --- | --- |
| `v` | `2`, or absent for the original v1 payload (still accepted during migration) |
| `device_id` | `^[a-z0-9-]{1,32}$` |
| `boot_id` | hex string |
| `seq` | integer ≥ 1 |
| `total` | 1–64 |
| `slots` | exactly `total` entries, with unique ids 1…`total` and a boolean `occupied` |
| `free` | must equal the number of unoccupied slots |
| `available` | `available` ≤ `free` |
| `entrance_gate`, `exit_gate` | one of `closed`, `opening`, `open`, `waiting_to_close`, `closing` |
| counters | integers 0…1e9 |
| `health.rssi` | −127…0 |
| `events` | ≤ 32, each with a known `type` |
| `t` (event time) | Unix seconds; `0` means "clock not synced", and the server derives the time from `up` and `uptime_s` |

Unknown top-level fields are dropped.

| Status | Meaning |
| --- | --- |
| 200 | Stored. Body: `{ ok, device_id, seq, events_stored, updated_at_ms, storage_mode }` |
| 400 | `invalid_json` or `invalid_payload` (with `details[]`) |
| 401 | `unauthorized` |
| 409 | `stale_sequence`: the server already has this or newer data from the same boot. Devices treat it as delivered. |
| 413 | `payload_too_large` |
| 500 | `server_not_configured`: no API key is set |
| 503 | `storage_not_configured` or `service_unavailable` |

Event types: `boot`, `entry_admitted`, `entry_confirmed`, `entry_abandoned`, `entry_denied`, `exit_passage`, `slot_occupied`, `slot_freed`, `gate_reversed`, `fault_raised`, `fault_cleared`.

## GET /api/status?device=lot-a

Returns the latest stored record plus:

- `initialized`, `online` (true when `age_s` ≤ `stale_after_s`)
- `age_s`, `stale_after_s`
- `storage_mode`, `server_time_ms`
- the derived fields `occupied` and `full`

It is cached at the edge for 5 s.

## GET /api/events?device=lot-a&limit=20

`{ device_id, events: [{ t, type, slot?, code? }] }`, newest first, with `limit` from 1 to 100. Cached 5 s.

## GET /api/history?device=lot-a&day=YYYY-MM-DD

Returns `{ device_id, date, today, has_data, totals: { entries, exits, denied, peak_occupied, total_slots }, hours: [{ hour, occupied, arrivals }] }`. Times are Asia/Manila; `day` defaults to today. Cached 60 s; data is kept for 90 days.

## GET /api/health

Returns `{ ok, checks: { api_key_configured, key_rotation_pending, redis_configured, storage, storage_mode, storage_latency_ms } }`: 200 when healthy, 503 otherwise. Not cached.
