#!/usr/bin/env node
/**
 * ViceM Masterlist Server (zero-dependency Node.js)
 *
 * Compatible with ViceM / VI:MP server heartbeat & launcher server browser:
 *   POST /heartbeat    -> registers/refreshes a server (with anti-spoof validation)
 *   GET  /servers      -> returns {"servers":[...]} sorted Featured -> Official -> Verified -> Players
 *   POST /admin/badge  -> sets verified/featured badges (Authorization: Bearer <ADMIN_KEY>)
 *   GET  /health       -> returns {"ok":true,"service":"vicem-masterlist","servers":N,"uptime":S}
 */
"use strict";

const http = require("node:http");
const net = require("node:net");
const crypto = require("node:crypto");

const PORT = Number(process.env.PORT || 8787);
const HOST = process.env.HOST || "0.0.0.0";
const TTL_SECONDS = Math.max(30, Number(process.env.TTL_SECONDS || 120));
const MAX_SERVERS = Math.max(10, Number(process.env.MAX_SERVERS || 500));
const MAX_PLAYERS_CAP = 255;
const MAX_BODY_BYTES = 8 * 1024;
const ADMIN_KEY = (process.env.ADMIN_KEY || "").trim();

function parseAddressSet(envValue) {
  return new Set(
    (envValue || "")
      .split(",")
      .map((s) => s.trim().toLowerCase())
      .filter(Boolean)
  );
}

// Comma-separated ip:port lists configurable directly in Render Dashboard env vars
const OFFICIAL_ENV = parseAddressSet(process.env.OFFICIAL_SERVERS);
const VERIFIED_ENV = parseAddressSet(process.env.VERIFIED_SERVERS);
const FEATURED_ENV = parseAddressSet(process.env.FEATURED_SERVERS);

/** @type {Map<string, { verified?: boolean, featured?: boolean }>} */
const adminBadges = new Map();

/** @type {Map<string, any>} */
const servers = new Map();

function getBadges(key) {
  const k = key.toLowerCase();
  const override = adminBadges.get(k) || {};
  const official = OFFICIAL_ENV.has(k);
  const featured = typeof override.featured === "boolean" ? override.featured : FEATURED_ENV.has(k);
  const verified =
    typeof override.verified === "boolean"
      ? override.verified
      : VERIFIED_ENV.has(k) || featured || official;
  return { official, verified, featured };
}

function timingSafeEqualStr(a, b) {
  const ba = Buffer.from(a, "utf8");
  const bb = Buffer.from(b, "utf8");
  if (ba.length !== bb.length) return false;
  return crypto.timingSafeEqual(ba, bb);
}

function isAuthorizedAdmin(req) {
  if (!ADMIN_KEY) return false;
  const auth = req.headers["authorization"];
  if (typeof auth !== "string") return false;
  const match = auth.match(/^Bearer\s+(.+)$/i);
  if (!match) return false;
  return timingSafeEqualStr(match[1].trim(), ADMIN_KEY);
}

function extractIPv4(req) {
  const xff = req.headers["x-forwarded-for"];
  let raw = "";
  if (typeof xff === "string" && xff.trim()) {
    raw = xff.split(",")[0].trim();
  } else {
    raw = req.socket.remoteAddress || "";
  }
  if (raw.startsWith("::ffff:")) raw = raw.slice(7);
  if (raw === "::1") raw = "127.0.0.1";
  return net.isIPv4(raw) ? raw : null;
}

function cleanName(name) {
  if (typeof name !== "string") return "ViceM Server";
  const cleaned = name
    .replace(/\^[0-9]/g, "")
    .replace(/[\x00-\x1f\x7f]/g, " ")
    .replace(/\s+/g, " ")
    .trim()
    .slice(0, 64);
  return cleaned || "ViceM Server";
}

function pruneExpired(now = Date.now()) {
  for (const [key, entry] of servers.entries()) {
    if (entry.expiresAt <= now) servers.delete(key);
  }
}

function sendJson(res, status, obj) {
  const body = JSON.stringify(obj);
  res.writeHead(status, {
    "Content-Type": "application/json; charset=utf-8",
    "Content-Length": Buffer.byteLength(body),
    "Cache-Control": "no-store",
    "Access-Control-Allow-Origin": "*",
  });
  res.end(body);
}

function readJsonBody(req) {
  return new Promise((resolve, reject) => {
    let size = 0;
    const chunks = [];
    req.on("data", (chunk) => {
      size += chunk.length;
      if (size > MAX_BODY_BYTES) {
        reject(new Error("body too large"));
        req.destroy();
        return;
      }
      chunks.push(chunk);
    });
    req.on("end", () => {
      try {
        const text = Buffer.concat(chunks).toString("utf8").trim();
        resolve(text ? JSON.parse(text) : {});
      } catch {
        reject(new Error("invalid JSON"));
      }
    });
    req.on("error", reject);
  });
}

const server = http.createServer(async (req, res) => {
  const url = new URL(req.url || "/", "http://localhost");
  const path = url.pathname;

  if (req.method === "OPTIONS") {
    res.writeHead(204, {
      "Access-Control-Allow-Origin": "*",
      "Access-Control-Allow-Methods": "GET, POST, OPTIONS",
      "Access-Control-Allow-Headers": "Content-Type, Authorization",
    });
    res.end();
    return;
  }

  if (req.method === "GET" && (path === "/health" || path === "/")) {
    pruneExpired();
    return sendJson(res, 200, {
      ok: true,
      service: "vicem-masterlist",
      servers: servers.size,
      ttl: TTL_SECONDS,
      uptime: Math.floor(process.uptime()),
    });
  }

  if (req.method === "GET" && path === "/servers") {
    pruneExpired();
    const list = Array.from(servers.entries())
      .map(([key, entry]) => {
        const badges = getBadges(key);
        const { expiresAt, lastSeen, ...pub } = entry;
        return { ...pub, ...badges };
      })
      .sort(
        (a, b) =>
          Number(b.featured) - Number(a.featured) ||
          Number(b.official) - Number(a.official) ||
          Number(b.verified) - Number(a.verified) ||
          b.players - a.players
      );
    return sendJson(res, 200, { servers: list });
  }

  if (req.method === "POST" && path === "/admin/badge") {
    if (!ADMIN_KEY) {
      return sendJson(res, 503, { ok: false, error: "ADMIN_KEY is not configured" });
    }
    if (!isAuthorizedAdmin(req)) {
      return sendJson(res, 401, { ok: false, error: "unauthorized" });
    }
    try {
      const body = await readJsonBody(req);
      const address = typeof body.address === "string" ? body.address.trim().toLowerCase() : "";
      if (!address || !address.includes(":")) {
        return sendJson(res, 400, { ok: false, error: "address (ip:port) required" });
      }
      const prev = adminBadges.get(address) || {};
      const next = { ...prev };
      if (typeof body.verified === "boolean") next.verified = body.verified;
      if (typeof body.featured === "boolean") next.featured = body.featured;
      adminBadges.set(address, next);
      const badges = getBadges(address);
      return sendJson(res, 200, { ok: true, address, ...badges });
    } catch (err) {
      return sendJson(res, 400, { ok: false, error: err.message || "bad request" });
    }
  }

  if (req.method === "POST" && path === "/heartbeat") {
    try {
      const body = await readJsonBody(req);
      const ip =
        (process.env.ALLOW_BODY_IP === "1" && typeof body.ip === "string" && net.isIPv4(body.ip.trim())
          ? body.ip.trim()
          : null) || extractIPv4(req);

      if (!ip) {
        return sendJson(res, 400, { ok: false, error: "IPv4 address required" });
      }

      const port = Number(body.port);
      if (!Number.isInteger(port) || port < 1 || port > 65535) {
        return sendJson(res, 400, { ok: false, error: "invalid port" });
      }

      // Anti-spoof validation on player counts
      const rawMax = body.max_players === undefined || body.max_players === null ? 32 : Number(body.max_players);
      if (!Number.isInteger(rawMax) || rawMax < 1 || rawMax > MAX_PLAYERS_CAP) {
        return sendJson(res, 400, { ok: false, error: `invalid max_players (must be 1..${MAX_PLAYERS_CAP})` });
      }
      const rawPlayers = body.players === undefined || body.players === null ? 0 : Number(body.players);
      if (!Number.isInteger(rawPlayers) || rawPlayers < 0 || rawPlayers > rawMax) {
        return sendJson(res, 400, { ok: false, error: "invalid players count (must be 0..max_players)" });
      }

      const version = typeof body.version === "string" ? body.version.trim().slice(0, 32) : "";
      const locked = Boolean(body.locked);
      const key = `${ip}:${port}`;

      pruneExpired();
      if (!servers.has(key) && servers.size >= MAX_SERVERS) {
        return sendJson(res, 503, { ok: false, error: "masterlist full" });
      }

      const now = Date.now();
      const badges = getBadges(key);
      servers.set(key, {
        name: cleanName(body.name),
        ip,
        port,
        players: rawPlayers,
        max_players: rawMax,
        version,
        locked,
        ...badges,
        lastSeen: now,
        expiresAt: now + TTL_SECONDS * 1000,
      });

      return sendJson(res, 200, { ok: true, verified: badges.verified, featured: badges.featured, ttl: TTL_SECONDS });
    } catch (err) {
      return sendJson(res, 400, { ok: false, error: err.message || "bad request" });
    }
  }

  return sendJson(res, 404, { ok: false, error: "not found" });
});

setInterval(() => pruneExpired(), 30_000).unref();

server.listen(PORT, HOST, () => {
  console.log(`[vicem-masterlist] listening on http://${HOST}:${PORT} (ttl=${TTL_SECONDS}s)`);
});
