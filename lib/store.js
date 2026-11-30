// Persistence on Upstash Redis (or Vercel KV, which is Upstash) over its REST API.
// No npm dependencies. An in-memory store is used ONLY outside production
// (local dev / preview without Redis); production without Redis fails loudly.
import { config, LIMITS, TIMEZONE_OFFSET_HOURS } from "./config.js";
import { HttpError } from "./http.js";

const keys = {
  latest: (d) => `parking:${d}:latest`,
  events: (d) => `parking:${d}:events`,
  day: (d, date) => `parking:${d}:day:${date}`
};

// ---------------------------------------------------------------------------
//  Backends
// ---------------------------------------------------------------------------
function redisBackend(url, token) {
  async function call(path, body) {
    const res = await fetch(`${url}${path}`, {
      method: "POST",
      headers: { Authorization: `Bearer ${token}`, "Content-Type": "application/json" },
      body: JSON.stringify(body),
      signal: AbortSignal.timeout(3500)
    });
    if (!res.ok) {
      const text = await res.text().catch(() => "");
      throw new Error(`Redis REST HTTP ${res.status}: ${text.slice(0, 200)}`);
    }
    return res.json();
  }
  return {
    mode: "redis",
    async command(args) {
      const data = await call("", args);
      if (data && data.error) throw new Error(`Redis error: ${data.error}`);
      return data ? data.result : null;
    },
    async pipeline(commands) {
      if (commands.length === 0) return [];
      const data = await call("/pipeline", commands);
      const failed = Array.isArray(data) ? data.find((r) => r && r.error) : null;
      if (failed) throw new Error(`Redis pipeline error: ${failed.error}`);
      return Array.isArray(data) ? data.map((r) => r.result) : [];
    }
  };
}

function memoryBackend() {
  const db = (globalThis.__parkingMemoryDb ||= new Map());
  const run = ([cmd, key, ...args]) => {
    switch (String(cmd).toUpperCase()) {
      case "PING": return "PONG";
      case "GET": return db.has(key) ? db.get(key) : null;
      case "SET": {
        const old = db.has(key) ? db.get(key) : null;
        db.set(key, args[0]);
        return args.includes("GET") ? old : "OK";
      }
      case "LPUSH": {
        const list = db.get(key) || [];
        for (const v of args) list.unshift(v);
        db.set(key, list);
        return list.length;
      }
      case "LTRIM": {
        const list = db.get(key) || [];
        db.set(key, list.slice(Number(args[0]), Number(args[1]) + 1));
        return "OK";
      }
      case "LRANGE": {
        const list = db.get(key) || [];
        return list.slice(Number(args[0]), Number(args[1]) + 1);
      }
      case "HSET": {
        const h = db.get(key) || {};
        for (let i = 0; i < args.length; i += 2) h[args[i]] = String(args[i + 1]);
        db.set(key, h);
        return args.length / 2;
      }
      case "HINCRBY": {
        const h = db.get(key) || {};
        h[args[0]] = String(Number(h[args[0]] || 0) + Number(args[1]));
        db.set(key, h);
        return Number(h[args[0]]);
      }
      case "HGETALL": {
        const h = db.get(key) || {};
        return Object.entries(h).flat();
      }
      case "EXPIRE": return 1;
      default: throw new Error(`memory backend: unsupported ${cmd}`);
    }
  };
  return {
    mode: "memory_fallback",
    async command(args) { return run(args); },
    async pipeline(commands) { return commands.map(run); }
  };
}

export function backend() {
  const cfg = config();
  if (cfg.redisUrl && cfg.redisToken) return redisBackend(cfg.redisUrl, cfg.redisToken);
  if (cfg.isProduction) throw new HttpError(503, "storage_not_configured");
  return memoryBackend();
}

// ---------------------------------------------------------------------------
//  Time helpers (Asia/Manila, UTC+8, no DST)
// ---------------------------------------------------------------------------
export function localDate(epochSec) {
  return new Date((epochSec + TIMEZONE_OFFSET_HOURS * 3600) * 1000).toISOString().slice(0, 10);
}
export function localHour(epochSec) {
  return new Date((epochSec + TIMEZONE_OFFSET_HOURS * 3600) * 1000).getUTCHours();
}
export function dayKeyToDate(dayKey) {
  const s = String(dayKey);
  return `${s.slice(0, 4)}-${s.slice(4, 6)}-${s.slice(6, 8)}`;
}

// ---------------------------------------------------------------------------
//  Operations
// ---------------------------------------------------------------------------

/**
 * Store a validated push. Returns { stored:true, storageMode, eventsStored } or
 * { stored:false, reason:"stale" } when the server already holds newer data
 * from the same boot (out-of-order or duplicate delivery).
 */
export async function saveTelemetry(validated, nowMs = Date.now()) {
  const db = backend();
  const { record, deviceId, events } = validated;
  const nowSec = Math.floor(nowMs / 1000);
  const latest = { ...record, updated_at_ms: nowMs };

  // One command on the hot path: SET ... GET swaps in the new value and
  // returns the previous one atomically.
  const previousRaw = await db.command(["SET", keys.latest(deviceId), JSON.stringify(latest), "GET"]);
  const previous = parseJson(previousRaw);
  if (
    previous &&
    record.boot_id &&
    previous.boot_id === record.boot_id &&
    Number(previous.seq) >= Number(record.seq)
  ) {
    await db.command(["SET", keys.latest(deviceId), previousRaw]); // put the newer data back
    return { stored: false, reason: "stale", storageMode: db.mode };
  }

  if (events.length === 0) return { stored: true, storageMode: db.mode, eventsStored: 0 };

  // Resolve event times: device clock when synced, otherwise derive from uptime.
  const resolved = events.map((e) => {
    let t = e.t;
    if (!t) t = nowSec - Math.max(0, (record.uptime_s || 0) - e.up);
    const out = { t, type: e.type };
    if (e.slot !== undefined) out.slot = e.slot;
    if (e.code !== undefined) out.code = e.code;
    return out;
  });

  const date = record.counters.day ? dayKeyToDate(record.counters.day) : localDate(nowSec);
  const dayKey = keys.day(deviceId, date);
  const commands = [
    ["LPUSH", keys.events(deviceId), ...resolved.map((e) => JSON.stringify(e))],
    ["LTRIM", keys.events(deviceId), 0, LIMITS.eventsKept - 1],
    [
      "HSET", dayKey,
      // Daily totals come from the device's own "today" counters, which are
      // only meaningful once its clock has synced (counters.day != 0).
      ...(record.counters.day
        ? [
            "entries", record.counters.entries_today,
            "exits", record.counters.exits_today,
            "denied", record.counters.denied_today,
            "peak", record.counters.peak_occupied_today
          ]
        : []),
      `occ_${String(localHour(nowSec)).padStart(2, "0")}`, record.occupied,
      "total", record.total,
      "updated_at", nowSec
    ],
    ["EXPIRE", dayKey, LIMITS.dayRetentionSeconds]
  ];
  // Arrivals per hour, for the dashboard chart.
  const arrivals = new Map();
  for (const e of resolved) {
    if (e.type !== "entry_confirmed" || localDate(e.t) !== date) continue;
    const field = `arr_${String(localHour(e.t)).padStart(2, "0")}`;
    arrivals.set(field, (arrivals.get(field) || 0) + 1);
  }
  for (const [field, n] of arrivals) commands.push(["HINCRBY", dayKey, field, n]);

  await db.pipeline(commands);
  return { stored: true, storageMode: db.mode, eventsStored: resolved.length };
}

export async function loadLatest(deviceId) {
  const db = backend();
  const raw = await db.command(["GET", keys.latest(deviceId)]);
  return { record: parseJson(raw), storageMode: db.mode };
}

export async function loadEvents(deviceId, limit) {
  const db = backend();
  const raw = await db.command(["LRANGE", keys.events(deviceId), 0, limit - 1]);
  // Newest first by event time (a reconnect can deliver an older backlog late).
  return (Array.isArray(raw) ? raw : [])
    .map(parseJson)
    .filter(Boolean)
    .sort((a, b) => (b.t || 0) - (a.t || 0));
}

export async function loadDay(deviceId, date) {
  const db = backend();
  const flat = await db.command(["HGETALL", keys.day(deviceId, date)]);
  const h = {};
  if (Array.isArray(flat)) for (let i = 0; i + 1 < flat.length; i += 2) h[flat[i]] = flat[i + 1];
  else if (flat && typeof flat === "object") Object.assign(h, flat);
  const num = (k) => (h[k] === undefined ? null : Number(h[k]));
  const hours = Array.from({ length: 24 }, (_, hour) => {
    const hh = String(hour).padStart(2, "0");
    return { hour, occupied: num(`occ_${hh}`), arrivals: num(`arr_${hh}`) ?? 0 };
  });
  return {
    date,
    has_data: Object.keys(h).length > 0,
    totals: {
      entries: num("entries") ?? 0,
      exits: num("exits") ?? 0,
      denied: num("denied") ?? 0,
      peak_occupied: num("peak") ?? 0,
      total_slots: num("total")
    },
    hours
  };
}

export async function ping() {
  const db = backend();
  const started = Date.now();
  const res = await db.command(["PING"]);
  return { ok: res === "PONG", latencyMs: Date.now() - started, storageMode: db.mode };
}

function parseJson(raw) {
  if (raw === null || raw === undefined) return null;
  if (typeof raw === "object") return raw;
  try {
    return JSON.parse(raw);
  } catch {
    return null;
  }
}
