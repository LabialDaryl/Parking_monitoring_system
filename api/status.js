import { loadTelemetry } from "../lib/store.js";

const STALE_THRESHOLD_SECONDS = 15;

export default async function handler(req, res) {
  res.setHeader("Cache-Control", "no-store, max-age=0");

  if (req.method !== "GET") {
    res.setHeader("Allow", "GET");
    return res.status(405).json({ error: "Method not allowed" });
  }

  try {
    const { record, storageMode } = await loadTelemetry();

    if (!record) {
      return res.status(200).json({
        initialized: false,
        online: false,
        age_s: null,
        storage_mode: storageMode,
        total: 4,
        free: 4,
        occupied: 0,
        full: false,
        slots: [
          { id: 1, occupied: false },
          { id: 2, occupied: false },
          { id: 3, occupied: false },
          { id: 4, occupied: false }
        ],
        entrance_gate: "closed",
        exit_gate: "closed",
        entries: 0,
        exits: 0,
        uptime_s: 0,
        rssi: 0
      });
    }

    const ageSec = Math.max(
      0,
      Math.floor((Date.now() - Number(record.updated_at_ms || 0)) / 1000)
    );

    return res.status(200).json({
      ...record,
      initialized: true,
      online: ageSec <= STALE_THRESHOLD_SECONDS,
      age_s: ageSec,
      storage_mode: storageMode
    });
  } catch (err) {
    return res.status(500).json({
      error: "Failed to load telemetry",
      detail: err.message
    });
  }
}
