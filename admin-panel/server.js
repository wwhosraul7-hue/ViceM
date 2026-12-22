#!/usr/bin/env node
/**
 * ViceM Web Admin Panel (Zero-Dependency Node.js)
 * Connects to a local or VPS ViceM server:
 *   - Reads /info.json & /players.json (or server HTTP endpoint)
 *   - Reads vicem-admin/saved_positions.json (/savepos coordinates!)
 *   - Views & updates server.cfg ensure lines
 *   - Streams recent server log tail
 * Protected by ADMIN_PASSWORD env var (Basic Auth or Bearer header / login token).
 */

const http = require('http');
const fs = require('fs');
const path = require('path');

const PORT = Number(process.env.PORT || 30121);
const ADMIN_PASSWORD = process.env.ADMIN_PASSWORD || 'vicem-admin';
const SERVER_DATA_DIR = path.resolve(process.env.VICEM_SERVER_DIR || path.join(__dirname, '..'));
const SERVER_HTTP_URL = (process.env.VICEM_SERVER_URL || 'http://127.0.0.1:7788').replace(/\/$/, '');
const SERVER_CFG_PATH = process.env.VICEM_SERVER_CFG || path.join(SERVER_DATA_DIR, 'server-pack.cfg');
const SERVER_LOG_PATH = process.env.VICEM_LOG_FILE || path.join(SERVER_DATA_DIR, 'server.log');
const POSITIONS_PATH =
  process.env.VICEM_POSITIONS_FILE ||
  path.join(SERVER_DATA_DIR, 'resources', 'vicem-admin', 'saved_positions.json');

const PUBLIC_INDEX = path.join(__dirname, 'public', 'index.html');

function jsonRes(res, status, data) {
  const body = JSON.stringify(data);
  res.writeHead(status, {
    'Content-Type': 'application/json; charset=utf-8',
    'Cache-Control': 'no-store',
  });
  res.end(body);
}

function readBody(req) {
  return new Promise((resolve, reject) => {
    let buf = '';
    req.on('data', (chunk) => {
      buf += chunk;
      if (buf.length > 256 * 1024) reject(new Error('Body too large'));
    });
    req.on('end', () => resolve(buf));
    req.on('error', reject);
  });
}

function isAuthed(req) {
  const auth = req.headers['authorization'] || '';
  if (auth === `Bearer ${ADMIN_PASSWORD}`) return true;
  if (auth.startsWith('Basic ')) {
    const decoded = Buffer.from(auth.slice(6), 'base64').toString('utf8');
    const pass = decoded.includes(':') ? decoded.split(':').slice(1).join(':') : decoded;
    if (pass === ADMIN_PASSWORD) return true;
  }
  const hdrPass = req.headers['x-admin-password'];
  if (hdrPass && hdrPass === ADMIN_PASSWORD) return true;
  return false;
}

function fetchJson(url, timeoutMs = 1500) {
  return new Promise((resolve) => {
    const req = http.get(url, { timeout: timeoutMs }, (r) => {
      let data = '';
      r.on('data', (c) => (data += c));
      r.on('end', () => {
        try { resolve(JSON.parse(data)); }
        catch { resolve(null); }
      });
    });
    req.on('error', () => resolve(null));
    req.on('timeout', () => { req.destroy(); resolve(null); });
  });
}

function readSavedPositions() {
  try {
    if (!fs.existsSync(POSITIONS_PATH)) return [];
    const parsed = JSON.parse(fs.readFileSync(POSITIONS_PATH, 'utf8'));
    return Array.isArray(parsed) ? parsed : [];
  } catch {
    return [];
  }
}

function readServerCfg() {
  try {
    if (!fs.existsSync(SERVER_CFG_PATH)) return '';
    return fs.readFileSync(SERVER_CFG_PATH, 'utf8');
  } catch {
    return '';
  }
}

function readLogTail(maxLines = 80) {
  try {
    if (!fs.existsSync(SERVER_LOG_PATH)) {
      return [
        '[admin-panel] Waiting for server.log at ' + SERVER_LOG_PATH,
        '[admin-panel] Tip: redirect vimp-server output to server.log or set VICEM_LOG_FILE.',
      ];
    }
    const lines = fs.readFileSync(SERVER_LOG_PATH, 'utf8').split(/\r?\n/).filter(Boolean);
    return lines.slice(-maxLines);
  } catch {
    return ['[admin-panel] Unable to read server log file.'];
  }
}

const server = http.createServer(async (req, res) => {
  const urlObj = new URL(req.url, `http://${req.headers.host || 'localhost'}`);
  const pathname = urlObj.pathname;

  // Health endpoint (public)
  if (pathname === '/health' && req.method === 'GET') {
    return jsonRes(res, 200, { ok: true, service: 'vicem-admin-panel', port: PORT });
  }

  // Dashboard HTML
  if ((pathname === '/' || pathname === '/index.html') && req.method === 'GET') {
    try {
      const html = fs.readFileSync(PUBLIC_INDEX, 'utf8');
      res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
      return res.end(html);
    } catch {
      res.writeHead(500);
      return res.end('Missing public/index.html');
    }
  }

  // Protected API routes
  if (pathname.startsWith('/api/')) {
    if (!isAuthed(req)) {
      return jsonRes(res, 401, { error: 'Unauthorized — provide x-admin-password or Bearer token' });
    }

    if (pathname === '/api/status' && req.method === 'GET') {
      const [info, players] = await Promise.all([
        fetchJson(`${SERVER_HTTP_URL}/info.json`),
        fetchJson(`${SERVER_HTTP_URL}/players.json`),
      ]);
      const cfg = readServerCfg();
      const ensured = cfg
        .split(/\r?\n/)
        .map((l) => l.trim())
        .filter((l) => /^ensure\s+/.test(l))
        .map((l) => l.replace(/^ensure\s+/, '').trim());

      return jsonRes(res, 200, {
        online: Boolean(info),
        serverUrl: SERVER_HTTP_URL,
        info: info || { hostname: 'Local ViceM Server (offline or unreachable)', maxClients: 32 },
        players: Array.isArray(players) ? players : [],
        ensuredResources: ensured,
        positionsCount: readSavedPositions().length,
      });
    }

    if (pathname === '/api/positions' && req.method === 'GET') {
      return jsonRes(res, 200, { file: POSITIONS_PATH, positions: readSavedPositions() });
    }

    if (pathname === '/api/config' && req.method === 'GET') {
      return jsonRes(res, 200, { file: SERVER_CFG_PATH, content: readServerCfg() });
    }

    if (pathname === '/api/config' && req.method === 'POST') {
      try {
        const raw = await readBody(req);
        const parsed = JSON.parse(raw || '{}');
        if (typeof parsed.content !== 'string') {
          return jsonRes(res, 400, { error: 'content string required' });
        }
        fs.writeFileSync(SERVER_CFG_PATH, parsed.content, 'utf8');
        return jsonRes(res, 200, { ok: true, file: SERVER_CFG_PATH });
      } catch (e) {
        return jsonRes(res, 400, { error: e.message });
      }
    }

    if (pathname === '/api/logs' && req.method === 'GET') {
      return jsonRes(res, 200, { file: SERVER_LOG_PATH, lines: readLogTail(100) });
    }

    return jsonRes(res, 404, { error: 'Not found' });
  }

  res.writeHead(404);
  res.end('Not found');
});

server.listen(PORT, '0.0.0.0', () => {
  console.log(`[ViceM Admin Panel] Listening on http://0.0.0.0:${PORT}`);
  console.log(`[ViceM Admin Panel] Server URL: ${SERVER_HTTP_URL} | CFG: ${SERVER_CFG_PATH}`);
});
