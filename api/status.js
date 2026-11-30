// GET /api/status?device=lot-a — current lot state for the dashboard.
// Cached at Vercel's edge for 5 s, so any number of viewers costs at most one
// function call (and one Redis read) per 5 s.
import { config } from "../lib/config.js";
import { allowMethods, CACHE, resolveDevice, sendError, sendJson } from "../lib/http.js";
import { loadLatest } from "../lib/store.js";

export default async function handler(req, res) {
  if (!allowMethods(req, res, ["GET"])) return;
  const cfg = config();
  try {
    const deviceId = resolveDevice(req, cfg.defaultDeviceId);
    const { record, storageMode } = await loadLatest(deviceId);
    const nowMs = Date.now();

    if (!record) {
      return sendJson(res, 200, {
        initialized: false,
        online: false,
        device_id: deviceId,
        age_s: null,
        stale_after_s: cfg.staleThresholdS,
        storage_mode: storageMode,
        server_time_ms: nowMs
      }, CACHE.status);
    }

    const ageS = Math.max(0, Math.floor((nowMs - Number(record.updated_at_ms || 0)) / 1000));
    return sendJson(res, 200, {
      ...record,
      initialized: true,
      online: ageS <= cfg.staleThresholdS,
      age_s: ageS,
      stale_after_s: cfg.staleThresholdS,
      storage_mode: storageMode,
      server_time_ms: nowMs
    }, CACHE.status);
  } catch (err) {
    return sendError(res, err, "status");
  }
}
