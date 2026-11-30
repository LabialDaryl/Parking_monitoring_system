// Test helpers: minimal Vercel-style req/res mocks. No dependencies.
import { Readable } from "node:stream";

export function makeReq({ method = "GET", url = "/", headers = {}, body, rawBody } = {}) {
  const req = rawBody !== undefined ? Readable.from([Buffer.from(rawBody)]) : Readable.from([]);
  req.method = method;
  req.url = url;
  req.headers = Object.fromEntries(Object.entries(headers).map(([k, v]) => [k.toLowerCase(), v]));
  if (body !== undefined) req.body = body;
  const u = new URL(url, "http://localhost");
  req.query = Object.fromEntries(u.searchParams.entries());
  return req;
}

export function makeRes() {
  const res = {
    statusCode: 200,
    headers: {},
    body: undefined,
    setHeader(k, v) { this.headers[k.toLowerCase()] = v; return this; },
    status(code) { this.statusCode = code; return this; },
    json(obj) { this.body = obj; return this; }
  };
  return res;
}

export async function call(handler, reqOpts) {
  const res = makeRes();
  await handler(makeReq(reqOpts), res);
  return res;
}

export function resetEnv(extra = {}) {
  for (const k of ["PARKING_API_KEY", "PARKING_API_KEY_NEXT", "KV_REST_API_URL", "KV_REST_API_TOKEN",
    "UPSTASH_REDIS_REST_URL", "UPSTASH_REDIS_REST_TOKEN", "VERCEL_ENV", "STALE_THRESHOLD_S", "DEFAULT_DEVICE_ID"]) {
    delete process.env[k];
  }
  Object.assign(process.env, extra);
  globalThis.__parkingMemoryDb = new Map();
}

export function v2Payload(overrides = {}) {
  return {
    v: 2,
    device_id: "lot-a",
    boot_id: "9f3c01ab",
    seq: 1,
    fw: "2.0.0",
    ts: 0,
    uptime_s: 100,
    total: 4,
    free: 2,
    available: 1,
    in_transit: 1,
    slots: [
      { id: 1, occupied: true },
      { id: 2, occupied: false },
      { id: 3, occupied: true },
      { id: 4, occupied: false }
    ],
    entrance_gate: "closed",
    exit_gate: "open",
    counters: {
      entries: 10, exits: 8, denied: 1, abandoned: 0, entrance_triggers: 11, exit_triggers: 8,
      day: 20261130, entries_today: 3, exits_today: 2, denied_today: 1, peak_occupied_today: 3
    },
    health: { rssi: -61, heap_free: 180000, heap_min: 150000, stack_hwm_loop: 3000,
      stack_hwm_cloud: 2100, reset_reason: "poweron", wifi_reconnects: 0, events_dropped: 0 },
    faults: [],
    events: [],
    ...overrides
  };
}

export const KEY = "test-key-0123456789abcdef";
export const authHeaders = { "x-api-key": KEY, "content-type": "application/json" };
