// API tests: run with `npm test` (Node's built-in test runner, no dependencies).
import { test, describe, beforeEach } from "node:test";
import assert from "node:assert/strict";

import telemetry from "../../api/telemetry.js";
import status from "../../api/status.js";
import events from "../../api/events.js";
import history from "../../api/history.js";
import health from "../../api/health.js";
import { validateTelemetry } from "../../lib/validate.js";
import { call, resetEnv, v2Payload, KEY, authHeaders } from "./helpers.js";

const post = (body, headers = authHeaders) =>
  call(telemetry, { method: "POST", url: "/api/telemetry", headers, body });

beforeEach(() => resetEnv({ PARKING_API_KEY: KEY }));

describe("authentication", () => {
  test("rejects a missing key with 401", async () => {
    const res = await post(v2Payload(), { "content-type": "application/json" });
    assert.equal(res.statusCode, 401);
  });

  test("rejects a wrong key with 401", async () => {
    const res = await post(v2Payload(), { "x-api-key": "nope" });
    assert.equal(res.statusCode, 401);
  });

  test("accepts Authorization: Bearer", async () => {
    const res = await post(v2Payload(), { authorization: `Bearer ${KEY}` });
    assert.equal(res.statusCode, 200);
  });

  test("accepts the NEXT key during rotation", async () => {
    resetEnv({ PARKING_API_KEY: KEY, PARKING_API_KEY_NEXT: "next-key-abcdefghijklmnop" });
    const res = await post(v2Payload(), { "x-api-key": "next-key-abcdefghijklmnop" });
    assert.equal(res.statusCode, 200);
  });

  test("returns 500 without leaking details when no key is configured", async () => {
    resetEnv({});
    const res = await post(v2Payload());
    assert.equal(res.statusCode, 500);
    assert.deepEqual(res.body, { error: "server_not_configured" });
  });

  test("only POST is allowed", async () => {
    const res = await call(telemetry, { method: "GET", headers: authHeaders });
    assert.equal(res.statusCode, 405);
    assert.equal(res.headers.allow, "POST");
  });
});

describe("payload validation", () => {
  const bad = (overrides, field) => {
    const r = validateTelemetry(v2Payload(overrides));
    assert.equal(r.ok, false, `expected rejection for ${field}`);
    assert.ok(r.errors.some((e) => e.startsWith(field)), `${field} not in ${r.errors.join("; ")}`);
  };

  test("accepts a valid v2 payload", () => {
    const r = validateTelemetry(v2Payload());
    assert.equal(r.ok, true, r.errors && r.errors.join("; "));
    assert.equal(r.record.occupied, 2);
    assert.equal(r.record.full, false);
  });

  test("rejects negative and non-integer numbers", () => {
    bad({ free: -1 }, "free");
    bad({ total: 4.5 }, "total");
    bad({ total: 0 }, "total");
    bad({ total: 65 }, "total");
  });

  test("rejects free that disagrees with the slot list", () => {
    bad({ free: 3 }, "free");
  });

  test("rejects available greater than free", () => {
    bad({ available: 3 }, "available");
  });

  test("rejects a slot list of the wrong length or with duplicate ids", () => {
    bad({ slots: [{ id: 1, occupied: true }] }, "slots");
    bad({ slots: [
      { id: 1, occupied: true }, { id: 1, occupied: false },
      { id: 3, occupied: true }, { id: 4, occupied: false }] }, "slots[1].id");
  });

  test("rejects unknown gate states", () => {
    bad({ entrance_gate: "<script>" }, "entrance_gate");
  });

  test("rejects bad device ids, boot ids and sequence numbers", () => {
    bad({ device_id: "Lot A" }, "device_id");
    bad({ boot_id: "zz" }, "boot_id");
    bad({ seq: 0 }, "seq");
  });

  test("rejects out-of-range health and counters", () => {
    bad({ health: { rssi: 10 } }, "health.rssi");
    bad({ counters: { entries: -5 } }, "counters.entries");
    bad({ counters: { entries: 1e10 } }, "counters.entries");
  });

  test("rejects too many or unknown events", () => {
    bad({ events: Array.from({ length: 33 }, () => ({ type: "boot", t: 0, up: 1 })) }, "events");
    bad({ events: [{ type: "launch_missiles", t: 0, up: 1 }] }, "events[0].type");
  });

  test("drops unknown top-level fields", () => {
    const r = validateTelemetry(v2Payload({ evil: "x".repeat(100) }));
    assert.equal(r.ok, true);
    assert.equal(r.record.evil, undefined);
  });

  test("still accepts the original v1 firmware payload", () => {
    const r = validateTelemetry({
      total: 4, free: 3, occupied: 1, full: false,
      slots: [{ id: 1, occupied: true }, { id: 2, occupied: false }, { id: 3, occupied: false }, { id: 4, occupied: false }],
      entrance_gate: "closed", exit_gate: "closed", entries: 5, exits: 4, uptime_s: 99, rssi: -70
    });
    assert.equal(r.ok, true, r.errors && r.errors.join("; "));
    assert.equal(r.deviceId, "lot-a");
    assert.equal(r.record.available, 3);
    assert.equal(r.record.counters.entries, 5);
  });

  test("rejects oversized bodies with 413", async () => {
    const res = await call(telemetry, {
      method: "POST", headers: { ...authHeaders, "content-length": "999999" }, body: v2Payload()
    });
    assert.equal(res.statusCode, 413);
  });

  test("rejects malformed JSON with 400", async () => {
    const res = await call(telemetry, { method: "POST", headers: authHeaders, rawBody: "{not json" });
    assert.equal(res.statusCode, 400);
    assert.equal(res.body.error, "invalid_json");
  });

  test("handler returns 400 with field details", async () => {
    const res = await post(v2Payload({ free: -1 }));
    assert.equal(res.statusCode, 400);
    assert.equal(res.body.error, "invalid_payload");
    assert.ok(res.body.details.length > 0);
  });
});

describe("ordering and storage", () => {
  test("stores a push and serves it from /api/status", async () => {
    assert.equal((await post(v2Payload())).statusCode, 200);
    const res = await call(status, { url: "/api/status" });
    assert.equal(res.statusCode, 200);
    assert.equal(res.body.initialized, true);
    assert.equal(res.body.online, true);
    assert.equal(res.body.available, 1);
    assert.match(res.headers["cache-control"], /s-maxage=5/);
  });

  test("rejects an older sequence from the same boot with 409", async () => {
    assert.equal((await post(v2Payload({ seq: 5 }))).statusCode, 200);
    const stale = await post(v2Payload({ seq: 4, free: 4, available: 4, in_transit: 0,
      slots: [1, 2, 3, 4].map((id) => ({ id, occupied: false })) }));
    assert.equal(stale.statusCode, 409);
    const res = await call(status, { url: "/api/status" });
    assert.equal(res.body.seq, 5, "newer data must be kept");
    assert.equal(res.body.free, 2);
  });

  test("treats a duplicate sequence as stale (409)", async () => {
    assert.equal((await post(v2Payload({ seq: 7 }))).statusCode, 200);
    assert.equal((await post(v2Payload({ seq: 7 }))).statusCode, 409);
  });

  test("accepts a lower sequence after a reboot (new boot_id)", async () => {
    assert.equal((await post(v2Payload({ seq: 900 }))).statusCode, 200);
    assert.equal((await post(v2Payload({ seq: 1, boot_id: "0000beef" }))).statusCode, 200);
  });

  test("status reports offline after the stale threshold", async () => {
    resetEnv({ PARKING_API_KEY: KEY, STALE_THRESHOLD_S: "10" });
    await post(v2Payload());
    const db = globalThis.__parkingMemoryDb;
    const key = "parking:lot-a:latest";
    const rec = JSON.parse(db.get(key));
    rec.updated_at_ms = Date.now() - 60_000;
    db.set(key, JSON.stringify(rec));
    const res = await call(status, { url: "/api/status" });
    assert.equal(res.body.online, false);
    assert.ok(res.body.age_s >= 59);
  });

  test("status before any push says not initialized", async () => {
    const res = await call(status, { url: "/api/status" });
    assert.equal(res.body.initialized, false);
  });

  test("status rejects an invalid device parameter", async () => {
    const res = await call(status, { url: "/api/status?device=../../etc" });
    assert.equal(res.statusCode, 400);
  });

  test("events are stored newest first with derived timestamps", async () => {
    const before = Math.floor(Date.now() / 1000);
    await post(v2Payload({ uptime_s: 100, events: [
      { type: "entry_admitted", t: 0, up: 90 },
      { type: "entry_confirmed", t: 0, up: 95, slot: 3 }
    ] }));
    const res = await call(events, { url: "/api/events?limit=10" });
    assert.equal(res.statusCode, 200);
    assert.equal(res.body.events.length, 2);
    assert.equal(res.body.events[0].type, "entry_confirmed");
    assert.equal(res.body.events[0].slot, 3);
    assert.ok(Math.abs(res.body.events[0].t - (before - 5)) <= 2, "time derived from uptime");
  });

  test("history aggregates daily totals and hourly arrivals", async () => {
    const t = Math.floor(Date.UTC(2026, 10, 30, 2, 15) / 1000); // 10:15 in Manila
    await post(v2Payload({ events: [{ type: "entry_confirmed", t, up: 1, slot: 1 }] }));
    const res = await call(history, { url: "/api/history?day=2026-11-30" });
    assert.equal(res.statusCode, 200);
    assert.equal(res.body.has_data, true);
    assert.equal(res.body.totals.entries, 3);
    assert.equal(res.body.totals.peak_occupied, 3);
    assert.equal(res.body.hours[10].arrivals, 1);
    assert.match(res.headers["cache-control"], /s-maxage=60/);
  });

  test("history rejects a malformed day", async () => {
    const res = await call(history, { url: "/api/history?day=yesterday" });
    assert.equal(res.statusCode, 400);
  });
});

describe("production safety", () => {
  test("production without Redis fails loudly instead of using memory", async () => {
    resetEnv({ PARKING_API_KEY: KEY, VERCEL_ENV: "production" });
    const res = await post(v2Payload());
    assert.equal(res.statusCode, 503);
    assert.deepEqual(res.body, { error: "storage_not_configured" });
  });

  test("Redis failure returns a generic 503 with no internal details", async () => {
    resetEnv({ PARKING_API_KEY: KEY, KV_REST_API_URL: "https://redis.invalid", KV_REST_API_TOKEN: "t" });
    const realFetch = globalThis.fetch;
    const realError = console.error;
    globalThis.fetch = async () => { throw new Error("connect ECONNREFUSED 10.0.0.1:443 secret-host"); };
    console.error = () => {};
    try {
      const res = await call(status, { url: "/api/status" });
      assert.equal(res.statusCode, 503);
      assert.deepEqual(res.body, { error: "service_unavailable" });
      assert.ok(!JSON.stringify(res.body).includes("secret-host"));
    } finally {
      globalThis.fetch = realFetch;
      console.error = realError;
    }
  });

  test("uses the Redis REST API and pipeline when configured", async () => {
    resetEnv({ PARKING_API_KEY: KEY, KV_REST_API_URL: "https://example.upstash.io/", KV_REST_API_TOKEN: "tok" });
    const calls = [];
    const realFetch = globalThis.fetch;
    globalThis.fetch = async (url, init) => {
      calls.push({ url, body: JSON.parse(init.body), auth: init.headers.Authorization });
      const body = url.endsWith("/pipeline") ? JSON.parse(init.body).map(() => ({ result: "OK" })) : { result: null };
      return new Response(JSON.stringify(body), { status: 200 });
    };
    try {
      const res = await post(v2Payload({ events: [{ type: "boot", t: 0, up: 1 }] }));
      assert.equal(res.statusCode, 200);
      assert.equal(calls[0].url, "https://example.upstash.io");
      assert.equal(calls[0].body[0], "SET");
      assert.equal(calls[0].body[3], "GET");
      assert.equal(calls[0].auth, "Bearer tok");
      assert.equal(calls[1].url, "https://example.upstash.io/pipeline");
      assert.equal(calls.length, 2, "one SET + one pipeline per push with events");
    } finally {
      globalThis.fetch = realFetch;
    }
  });

  test("heartbeat without events costs a single Redis command", async () => {
    resetEnv({ PARKING_API_KEY: KEY, KV_REST_API_URL: "https://example.upstash.io", KV_REST_API_TOKEN: "tok" });
    let n = 0;
    const realFetch = globalThis.fetch;
    globalThis.fetch = async () => { n++; return new Response(JSON.stringify({ result: null }), { status: 200 }); };
    try {
      assert.equal((await post(v2Payload())).statusCode, 200);
      assert.equal(n, 1);
    } finally {
      globalThis.fetch = realFetch;
    }
  });
});

describe("health", () => {
  test("healthy with key + storage", async () => {
    const res = await call(health, { url: "/api/health" });
    assert.equal(res.statusCode, 200);
    assert.equal(res.body.checks.storage, "ok");
  });

  test("unhealthy in production without Redis", async () => {
    resetEnv({ PARKING_API_KEY: KEY, VERCEL_ENV: "production" });
    const realError = console.error;
    console.error = () => {};
    try {
      const res = await call(health, { url: "/api/health" });
      assert.equal(res.statusCode, 503);
      assert.equal(res.body.checks.storage, "not_configured");
    } finally {
      console.error = realError;
    }
  });
});
