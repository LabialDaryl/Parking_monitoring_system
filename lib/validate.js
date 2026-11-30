// Strict, dependency-free validation of device telemetry.
// Accepts payload v2 (current firmware) and v1 (original firmware) so the API
// can be deployed before every device is reflashed. Returns a normalised record.
import { LIMITS } from "./config.js";

export const GATE_STATES = Object.freeze(["closed", "opening", "open", "waiting_to_close", "closing"]);
export const EVENT_TYPES = Object.freeze([
  "boot", "entry_admitted", "entry_confirmed", "entry_abandoned", "entry_denied",
  "exit_passage", "slot_occupied", "slot_freed", "gate_reversed", "fault_raised", "fault_cleared"
]);
const COUNTER_KEYS = [
  "entries", "exits", "denied", "abandoned", "entrance_triggers", "exit_triggers",
  "entries_today", "exits_today", "denied_today", "peak_occupied_today"
];
const HEALTH_INT_KEYS = ["heap_free", "heap_min", "stack_hwm_loop", "stack_hwm_cloud", "wifi_reconnects", "events_dropped"];
const ID_RE = /^[a-z0-9-]{1,32}$/;
const CODE_RE = /^[a-z0-9_]{1,32}$/;
const MAX_U32 = 4294967295;

const isInt = (v, min, max) => Number.isInteger(v) && v >= min && v <= max;

export function validateTelemetry(body, { defaultDeviceId = "lot-a" } = {}) {
  const errors = [];
  const err = (field, msg) => errors.push(`${field}: ${msg}`);

  if (!body || typeof body !== "object" || Array.isArray(body)) {
    return { ok: false, errors: ["body: must be a JSON object"] };
  }

  const version = body.v === undefined ? 1 : body.v;
  if (version !== 1 && version !== 2) err("v", "must be 1 or 2");
  const v2 = version === 2;

  // ---- identity / ordering ----
  let deviceId = defaultDeviceId;
  if (v2 || body.device_id !== undefined) {
    if (typeof body.device_id !== "string" || !ID_RE.test(body.device_id)) {
      err("device_id", "1-32 chars of a-z, 0-9, -");
    } else {
      deviceId = body.device_id;
    }
  }
  let bootId = null;
  let seq = null;
  if (v2) {
    if (typeof body.boot_id !== "string" || !/^[0-9a-f]{1,16}$/.test(body.boot_id)) err("boot_id", "hex string");
    else bootId = body.boot_id;
    if (!isInt(body.seq, 1, MAX_U32)) err("seq", "integer >= 1");
    else seq = body.seq;
  }
  const fw = body.fw === undefined ? (v2 ? null : "1.x") : body.fw;
  if (fw !== null && (typeof fw !== "string" || !/^[0-9A-Za-z.+-]{1,16}$/.test(fw))) err("fw", "short version string");
  const ts = body.ts === undefined ? 0 : body.ts;
  if (!isInt(ts, 0, MAX_U32)) err("ts", "unix seconds or 0");
  const uptime = body.uptime_s === undefined ? 0 : body.uptime_s;
  if (!isInt(uptime, 0, Number.MAX_SAFE_INTEGER)) err("uptime_s", "non-negative integer");

  // ---- slots ----
  const total = body.total;
  if (!isInt(total, 1, LIMITS.maxSlots)) err("total", `integer 1-${LIMITS.maxSlots}`);
  const slots = [];
  if (!Array.isArray(body.slots)) {
    err("slots", "array required");
  } else if (isInt(total, 1, LIMITS.maxSlots) && body.slots.length !== total) {
    err("slots", `length must equal total (${total})`);
  } else {
    const seen = new Set();
    body.slots.forEach((s, i) => {
      if (!s || typeof s !== "object") return err(`slots[${i}]`, "object required");
      if (!isInt(s.id, 1, total) || seen.has(s.id)) return err(`slots[${i}].id`, "unique integer 1..total");
      if (typeof s.occupied !== "boolean") return err(`slots[${i}].occupied`, "boolean");
      seen.add(s.id);
      slots.push({ id: s.id, occupied: s.occupied });
    });
    slots.sort((a, b) => a.id - b.id);
  }

  const free = body.free;
  if (!isInt(free, 0, LIMITS.maxSlots)) err("free", "integer 0..total");
  const available = v2 ? body.available : body.free;
  const inTransit = v2 ? body.in_transit : 0;
  if (v2 && !isInt(available, 0, LIMITS.maxSlots)) err("available", "integer 0..free");
  if (v2 && !isInt(inTransit, 0, LIMITS.maxSlots)) err("in_transit", "integer 0..total");
  if (errors.length === 0) {
    const unoccupied = slots.filter((s) => !s.occupied).length;
    if (free !== unoccupied) err("free", `must equal unoccupied slots (${unoccupied})`);
    if (available > free) err("available", "cannot exceed free");
    if (inTransit > total) err("in_transit", "cannot exceed total");
  }

  // ---- gates ----
  for (const g of ["entrance_gate", "exit_gate"]) {
    if (!GATE_STATES.includes(body[g])) err(g, `one of ${GATE_STATES.join("|")}`);
  }

  // ---- counters ----
  const counters = {};
  const rawCounters = v2 ? body.counters : { entries: body.entries ?? 0, exits: body.exits ?? 0 };
  if (!rawCounters || typeof rawCounters !== "object") {
    err("counters", "object required");
  } else {
    for (const key of COUNTER_KEYS) {
      const val = rawCounters[key] ?? 0;
      if (!isInt(val, 0, LIMITS.maxCounter)) err(`counters.${key}`, "integer 0..1e9");
      else counters[key] = val;
    }
    const day = rawCounters.day ?? 0;
    if (day !== 0 && !(isInt(day, 20200101, 20991231))) err("counters.day", "YYYYMMDD or 0");
    else counters.day = day;
  }

  // ---- health ----
  const health = { rssi: 0, reset_reason: "unknown" };
  const rawHealth = v2 ? body.health ?? {} : { rssi: body.rssi ?? 0 };
  if (typeof rawHealth !== "object") {
    err("health", "object");
  } else {
    const rssi = rawHealth.rssi ?? 0;
    if (!isInt(rssi, -127, 0)) err("health.rssi", "integer -127..0");
    else health.rssi = rssi;
    for (const key of HEALTH_INT_KEYS) {
      if (rawHealth[key] === undefined) continue;
      if (!isInt(rawHealth[key], 0, MAX_U32)) err(`health.${key}`, "non-negative integer");
      else health[key] = rawHealth[key];
    }
    if (rawHealth.reset_reason !== undefined) {
      if (typeof rawHealth.reset_reason !== "string" || !CODE_RE.test(rawHealth.reset_reason)) {
        err("health.reset_reason", "short identifier");
      } else {
        health.reset_reason = rawHealth.reset_reason;
      }
    }
  }

  // ---- faults ----
  const faults = [];
  const rawFaults = body.faults ?? [];
  if (!Array.isArray(rawFaults) || rawFaults.length > 32) err("faults", "array of at most 32 codes");
  else rawFaults.forEach((f, i) => (typeof f === "string" && CODE_RE.test(f) ? faults.push(f) : err(`faults[${i}]`, "code")));

  // ---- events ----
  const events = [];
  const rawEvents = body.events ?? [];
  if (!Array.isArray(rawEvents) || rawEvents.length > LIMITS.maxEvents) {
    err("events", `array of at most ${LIMITS.maxEvents}`);
  } else {
    rawEvents.forEach((e, i) => {
      if (!e || typeof e !== "object") return err(`events[${i}]`, "object");
      if (!EVENT_TYPES.includes(e.type)) return err(`events[${i}].type`, "unknown type");
      const t = e.t ?? 0;
      const up = e.up ?? 0;
      if (!isInt(t, 0, MAX_U32)) return err(`events[${i}].t`, "unix seconds or 0");
      if (!isInt(up, 0, MAX_U32)) return err(`events[${i}].up`, "non-negative integer");
      const ev = { type: e.type, t, up };
      if (e.slot !== undefined) {
        if (!isInt(e.slot, 1, LIMITS.maxSlots)) return err(`events[${i}].slot`, "slot number");
        ev.slot = e.slot;
      }
      if (e.code !== undefined) {
        if (typeof e.code !== "string" || !CODE_RE.test(e.code)) return err(`events[${i}].code`, "code");
        ev.code = e.code;
      }
      events.push(ev);
    });
  }

  if (errors.length) return { ok: false, errors };

  return {
    ok: true,
    version,
    deviceId,
    bootId,
    seq,
    events,
    record: {
      device_id: deviceId,
      fw,
      boot_id: bootId,
      seq,
      device_ts: ts,
      uptime_s: uptime,
      total,
      free,
      available,
      in_transit: inTransit,
      occupied: total - free,
      full: available === 0,
      slots,
      entrance_gate: body.entrance_gate,
      exit_gate: body.exit_gate,
      counters,
      health,
      faults
    }
  };
}
