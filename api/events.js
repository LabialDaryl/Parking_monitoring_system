// GET /api/events?device=lot-a&limit=20 — recent activity, newest first.
import { config } from "../lib/config.js";
import { allowMethods, CACHE, queryParam, resolveDevice, sendError, sendJson } from "../lib/http.js";
import { loadEvents } from "../lib/store.js";

export default async function handler(req, res) {
  if (!allowMethods(req, res, ["GET"])) return;
  const cfg = config();
  try {
    const deviceId = resolveDevice(req, cfg.defaultDeviceId);
    const raw = Number.parseInt(queryParam(req, "limit") ?? "20", 10);
    const limit = Number.isFinite(raw) ? Math.min(100, Math.max(1, raw)) : 20;
    const events = await loadEvents(deviceId, limit);
    return sendJson(res, 200, { device_id: deviceId, events }, CACHE.events);
  } catch (err) {
    return sendError(res, err, "events");
  }
}
