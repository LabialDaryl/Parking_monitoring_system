// Central runtime configuration, read from environment variables on each call
// so tests can change process.env between cases.

export const LIMITS = Object.freeze({
  maxBodyBytes: 4096,
  maxSlots: 64,
  maxEvents: 32,
  maxCounter: 1e9,
  eventsKept: 500,
  dayRetentionSeconds: 90 * 24 * 3600
});

export const TIMEZONE_OFFSET_HOURS = 8; // Asia/Manila (no DST)

export function config() {
  const env = process.env;
  return {
    apiKeys: [env.PARKING_API_KEY, env.PARKING_API_KEY_NEXT].filter(
      (k) => typeof k === "string" && k.length > 0
    ),
    redisUrl: (env.KV_REST_API_URL || env.UPSTASH_REDIS_REST_URL || "").replace(/\/+$/, ""),
    redisToken: env.KV_REST_API_TOKEN || env.UPSTASH_REDIS_REST_TOKEN || "",
    isProduction: env.VERCEL_ENV === "production",
    staleThresholdS: clampInt(env.STALE_THRESHOLD_S, 150, 10, 3600),
    defaultDeviceId: /^[a-z0-9-]{1,32}$/.test(env.DEFAULT_DEVICE_ID || "")
      ? env.DEFAULT_DEVICE_ID
      : "lot-a"
  };
}

function clampInt(value, fallback, min, max) {
  const n = Number.parseInt(value, 10);
  if (!Number.isFinite(n)) return fallback;
  return Math.min(max, Math.max(min, n));
}
