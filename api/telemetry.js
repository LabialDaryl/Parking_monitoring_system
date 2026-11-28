import crypto from "node:crypto";
import { saveTelemetry } from "../lib/store.js";

function timingSafeMatch(provided, expected) {
  const hashA = crypto.createHash("sha256").update(String(provided || "")).digest();
  const hashB = crypto.createHash("sha256").update(String(expected || "")).digest();
  return crypto.timingSafeEqual(hashA, hashB);
}

function extractApiKey(req) {
  const headerKey = req.headers["x-api-key"];
  if (typeof headerKey === "string" && headerKey.length > 0) {
    return headerKey.trim();
  }
  const auth = req.headers["authorization"];
  if (typeof auth === "string" && auth.toLowerCase().startsWith("bearer ")) {
    return auth.slice(7).trim();
  }
  return "";
}

async function parseJsonBody(req) {
  if (req.body && typeof req.body === "object") {
    return req.body;
  }
  if (typeof req.body === "string") {
    return JSON.parse(req.body);
  }
  const chunks = [];
  for await (const chunk of req) {
    chunks.push(chunk);
  }
  const raw = Buffer.concat(chunks).toString("utf8");
  return JSON.parse(raw);
}

export default async function handler(req, res) {
  res.setHeader("Cache-Control", "no-store, max-age=0");

  if (req.method !== "POST") {
    res.setHeader("Allow", "POST");
    return res.status(405).json({ error: "Method not allowed" });
  }

  const expectedKey = process.env.PARKING_API_KEY || "";
  if (!expectedKey) {
    return res.status(500).json({
      error: "PARKING_API_KEY environment variable is not configured on Vercel"
    });
  }

  const providedKey = extractApiKey(req);
  if (!providedKey || !timingSafeMatch(providedKey, expectedKey)) {
    return res.status(401).json({ error: "Unauthorized" });
  }

  let body;
  try {
    body = await parseJsonBody(req);
  } catch {
    return res.status(400).json({ error: "Invalid JSON payload" });
  }

  if (
    !body ||
    typeof body.total !== "number" ||
    typeof body.free !== "number" ||
    typeof body.occupied !== "number" ||
    !Array.isArray(body.slots) ||
    body.slots.length === 0
  ) {
    return res.status(400).json({ error: "Missing required parking telemetry fields" });
  }

  const slots = body.slots.map((slot, idx) => ({
    id: Number(slot.id || idx + 1),
    occupied: Boolean(slot.occupied)
  }));

  const nowMs = Date.now();
  const record = {
    total: Number(body.total),
    free: Number(body.free),
    occupied: Number(body.occupied),
    full: Boolean(body.full),
    slots,
    entrance_gate: String(body.entrance_gate || "unknown"),
    exit_gate: String(body.exit_gate || "unknown"),
    entries: Number(body.entries || 0),
    exits: Number(body.exits || 0),
    uptime_s: Number(body.uptime_s || 0),
    rssi: Number(body.rssi || 0),
    updated_at_ms: nowMs
  };

  try {
    const storageMode = await saveTelemetry(record);
    return res.status(200).json({
      ok: true,
      updated_at_ms: nowMs,
      storage_mode: storageMode
    });
  } catch (err) {
    return res.status(500).json({
      error: "Failed to persist telemetry",
      detail: err.message
    });
  }
}
