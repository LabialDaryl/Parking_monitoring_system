import crypto from "node:crypto";
import { LIMITS } from "./config.js";

export class HttpError extends Error {
  constructor(status, code, extra = {}) {
    super(code);
    this.status = status;
    this.code = code;
    this.extra = extra;
  }
}

export const CACHE = Object.freeze({
  none: "no-store, max-age=0",
  // Vercel's CDN serves one cached copy to every viewer for 5 s, so the number
  // of function calls does not grow with the number of open dashboards.
  status: "public, max-age=0, s-maxage=5, stale-while-revalidate=10",
  events: "public, max-age=0, s-maxage=5, stale-while-revalidate=10",
  history: "public, max-age=0, s-maxage=60, stale-while-revalidate=120"
});

export function sendJson(res, status, body, cacheControl = CACHE.none) {
  res.setHeader("Cache-Control", cacheControl);
  res.setHeader("Content-Type", "application/json; charset=utf-8");
  res.setHeader("X-Content-Type-Options", "nosniff");
  return res.status(status).json(body);
}

export function allowMethods(req, res, methods) {
  if (methods.includes(req.method)) return true;
  res.setHeader("Allow", methods.join(", "));
  sendJson(res, 405, { error: "method_not_allowed" });
  return false;
}

// Generic error responses: details go to the server log, never to the client.
export function sendError(res, err, context) {
  if (err instanceof HttpError) {
    return sendJson(res, err.status, { error: err.code, ...err.extra });
  }
  console.error(`[${context}]`, err);
  return sendJson(res, 503, { error: "service_unavailable" });
}

function sha256(value) {
  return crypto.createHash("sha256").update(String(value ?? "")).digest();
}

// Constant-time comparison against every configured key (current + next).
export function isAuthorized(req, keys) {
  const provided = extractApiKey(req);
  if (!provided || keys.length === 0) return false;
  const providedHash = sha256(provided);
  let match = false;
  for (const key of keys) {
    match = crypto.timingSafeEqual(providedHash, sha256(key)) || match;
  }
  return match;
}

export function extractApiKey(req) {
  const headerKey = req.headers["x-api-key"];
  if (typeof headerKey === "string" && headerKey.trim()) return headerKey.trim();
  const auth = req.headers.authorization;
  if (typeof auth === "string" && auth.toLowerCase().startsWith("bearer ")) {
    return auth.slice(7).trim();
  }
  return "";
}

export async function readJsonBody(req, maxBytes = LIMITS.maxBodyBytes) {
  const declared = Number(req.headers["content-length"] || 0);
  if (declared > maxBytes) throw new HttpError(413, "payload_too_large");

  // Vercel may have parsed the body already.
  if (req.body !== undefined && req.body !== null && req.body !== "") {
    if (typeof req.body === "object" && !Buffer.isBuffer(req.body)) {
      if (JSON.stringify(req.body).length > maxBytes) throw new HttpError(413, "payload_too_large");
      return req.body;
    }
    const text = Buffer.isBuffer(req.body) ? req.body.toString("utf8") : String(req.body);
    if (Buffer.byteLength(text) > maxBytes) throw new HttpError(413, "payload_too_large");
    return parse(text);
  }

  const chunks = [];
  let size = 0;
  for await (const chunk of req) {
    size += chunk.length;
    if (size > maxBytes) throw new HttpError(413, "payload_too_large");
    chunks.push(chunk);
  }
  return parse(Buffer.concat(chunks).toString("utf8"));
}

function parse(text) {
  try {
    return JSON.parse(text);
  } catch {
    throw new HttpError(400, "invalid_json");
  }
}

export function queryParam(req, name) {
  if (req.query && typeof req.query[name] === "string") return req.query[name];
  try {
    return new URL(req.url, "http://localhost").searchParams.get(name);
  } catch {
    return null;
  }
}

// ?device=<id> with validation; falls back to the configured default lot.
export function resolveDevice(req, defaultDeviceId) {
  const requested = queryParam(req, "device");
  if (requested === null || requested === "") return defaultDeviceId;
  if (!/^[a-z0-9-]{1,32}$/.test(requested)) throw new HttpError(400, "invalid_device");
  return requested;
}
