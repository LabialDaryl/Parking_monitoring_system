// GET /api/health — for uptime monitors. 200 when configured and Redis answers,
// 503 otherwise. Reports configuration problems without revealing secrets.
import { config } from "../lib/config.js";
import { allowMethods, sendJson } from "../lib/http.js";
import { ping } from "../lib/store.js";

export default async function handler(req, res) {
  if (!allowMethods(req, res, ["GET"])) return;
  const cfg = config();
  const checks = {
    api_key_configured: cfg.apiKeys.length > 0,
    key_rotation_pending: cfg.apiKeys.length > 1,
    redis_configured: Boolean(cfg.redisUrl && cfg.redisToken),
    storage: "unknown"
  };
  try {
    const p = await ping();
    checks.storage = p.ok ? "ok" : "error";
    checks.storage_mode = p.storageMode;
    checks.storage_latency_ms = p.latencyMs;
  } catch (err) {
    console.error("[health]", err);
    checks.storage = err && err.code === "storage_not_configured" ? "not_configured" : "unreachable";
  }
  const healthy =
    checks.api_key_configured &&
    checks.storage === "ok" &&
    (checks.redis_configured || !cfg.isProduction);
  return sendJson(res, healthy ? 200 : 503, { ok: healthy, checks, time_ms: Date.now() });
}
