#!/usr/bin/env node
/**
 * ViceM Masterlist Server (zero-dependency Node.js)
 *
 * Compatible with ViceM / VI:MP server heartbeat & launcher server browser:
 *   POST /heartbeat   -> registers/refreshes a server, returns {"ok":true,"verified":true,"ttl":120}
 *   GET  /servers     -> returns {"servers":[...]} for the launcher's Public tab
 *   GET  /health      -> returns {"ok":true,"service":"vicem-masterlist","servers":N,"uptime":S}
 */
"use strict";

const http = require("node:http");
const net = require("node:net");

const PORT = Number(process.env.PORT || 8787);
const HOST = process.env.HOST || "0.0.0.0";
const TTL_SECONDS = Math.max(30, Number(process.env.TTL_SECONDS || 120));
const MAX_SERVERS = Math.max(10, Number(process.env.MAX_SERVERS || 500));
const MAX_BODY_BYTES = 8 * 1024;

// Comma-separated list of official ip:port entries, e.g. "203.0.113.10:7788"
const OFFICIAL = new Set(
  (process.env.OFFICIAL_SERVERS || "")
    .split(",")
    .map((s) => s.trim().toLowerCase())
    .filter(Boolean)
);

/** @type {Map<string, any>} */
const servers = new Map();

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
      "Access-Control-Allow-Headers": "Content-Type",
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
    const list = Array.from(servers.values())
      .sort((a, b) => Number(b.official) - Number(a.official) || b.players - a.players)
      .map(({ expiresAt, lastSeen, ...pub }) => pub);
    return sendJson(res, 200, { servers: list });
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

      const maxPlayers = Number.isInteger(Number(body.max_players))
        ? Math.max(1, Math.min(1000, Number(body.max_players)))
        : 32;
      const players = Number.isInteger(Number(body.players))
        ? Math.max(0, Math.min(maxPlayers, Number(body.players)))
        : 0;
      const version = typeof body.version === "string" ? body.version.trim().slice(0, 32) : "";
      const locked = Boolean(body.locked);
      const key = `${ip}:${port}`;

      pruneExpired();
      if (!servers.has(key) && servers.size >= MAX_SERVERS) {
        return sendJson(res, 503, { ok: false, error: "masterlist full" });
      }

      const now = Date.now();
      servers.set(key, {
        name: cleanName(body.name),
        ip,
        port,
        players,
        max_players: maxPlayers,
        version,
        verified: true,
        locked,
        official: OFFICIAL.has(key.toLowerCase()),
        lastSeen: now,
        expiresAt: now + TTL_SECONDS * 1000,
      });

      return sendJson(res, 200, { ok: true, verified: true, ttl: TTL_SECONDS });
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
