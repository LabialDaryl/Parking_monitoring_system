// GET /api/history?device=lot-a&day=YYYY-MM-DD — daily totals and hourly series.
// Defaults to today in Asia/Manila. Kept for 90 days.
import { config } from "../lib/config.js";
import { allowMethods, CACHE, HttpError, queryParam, resolveDevice, sendError, sendJson } from "../lib/http.js";
import { loadDay, localDate } from "../lib/store.js";

export default async function handler(req, res) {
  if (!allowMethods(req, res, ["GET"])) return;
  const cfg = config();
  try {
    const deviceId = resolveDevice(req, cfg.defaultDeviceId);
    const today = localDate(Math.floor(Date.now() / 1000));
    const day = queryParam(req, "day") || today;
    if (!/^\d{4}-\d{2}-\d{2}$/.test(day) || Number.isNaN(Date.parse(`${day}T00:00:00Z`))) {
      throw new HttpError(400, "invalid_day", { expected: "YYYY-MM-DD" });
    }
    const history = await loadDay(deviceId, day);
    return sendJson(res, 200, { device_id: deviceId, today, ...history }, CACHE.history);
  } catch (err) {
    return sendError(res, err, "history");
  }
}
