// POST /api/telemetry — authenticated device push (payload v2; v1 still accepted).
import { config } from "../lib/config.js";
import { allowMethods, isAuthorized, readJsonBody, sendError, sendJson } from "../lib/http.js";
import { validateTelemetry } from "../lib/validate.js";
import { saveTelemetry } from "../lib/store.js";

export default async function handler(req, res) {
  if (!allowMethods(req, res, ["POST"])) return;
  const cfg = config();

  if (cfg.apiKeys.length === 0) {
    console.error("[telemetry] PARKING_API_KEY is not set");
    return sendJson(res, 500, { error: "server_not_configured" });
  }
  if (!isAuthorized(req, cfg.apiKeys)) {
    return sendJson(res, 401, { error: "unauthorized" });
  }

  try {
    const body = await readJsonBody(req);
    const result = validateTelemetry(body, { defaultDeviceId: cfg.defaultDeviceId });
    if (!result.ok) {
      return sendJson(res, 400, { error: "invalid_payload", details: result.errors.slice(0, 20) });
    }

    const nowMs = Date.now();
    const saved = await saveTelemetry(result, nowMs);
    if (!saved.stored) {
      // The device treats 409 as "already delivered" and drops the batch.
      return sendJson(res, 409, { error: "stale_sequence" });
    }
    return sendJson(res, 200, {
      ok: true,
      device_id: result.deviceId,
      seq: result.seq,
      events_stored: saved.eventsStored,
      updated_at_ms: nowMs,
      storage_mode: saved.storageMode
    });
  } catch (err) {
    return sendError(res, err, "telemetry");
  }
}
