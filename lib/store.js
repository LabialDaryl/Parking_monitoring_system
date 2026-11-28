const TELEMETRY_KEY = "smart_parking:latest";

function getRedisConfig() {
  const url =
    process.env.KV_REST_API_URL ||
    process.env.UPSTASH_REDIS_REST_URL ||
    "";
  const token =
    process.env.KV_REST_API_TOKEN ||
    process.env.UPSTASH_REDIS_REST_TOKEN ||
    "";

  if (url && token) {
    return { url: url.replace(/\/+$/, ""), token };
  }
  return null;
}

async function redisCommand(config, args) {
  const res = await fetch(config.url, {
    method: "POST",
    headers: {
      Authorization: `Bearer ${config.token}`,
      "Content-Type": "application/json"
    },
    body: JSON.stringify(args),
    signal: AbortSignal.timeout(3500)
  });

  if (!res.ok) {
    const text = await res.text().catch(() => "");
    throw new Error(`Redis REST HTTP ${res.status}: ${text}`);
  }

  return res.json();
}

export async function saveTelemetry(record) {
  const config = getRedisConfig();
  if (config) {
    await redisCommand(config, ["SET", TELEMETRY_KEY, JSON.stringify(record)]);
    return "redis";
  }

  globalThis.__parkingMemoryStore = record;
  return "memory_fallback";
}

export async function loadTelemetry() {
  const config = getRedisConfig();
  if (config) {
    const data = await redisCommand(config, ["GET", TELEMETRY_KEY]);
    if (!data || data.result === null || data.result === undefined) {
      return { record: null, storageMode: "redis" };
    }
    const parsed =
      typeof data.result === "string" ? JSON.parse(data.result) : data.result;
    return { record: parsed, storageMode: "redis" };
  }

  return {
    record: globalThis.__parkingMemoryStore || null,
    storageMode: "memory_fallback"
  };
}
