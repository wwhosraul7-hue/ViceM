# ViceM Web Admin Panel

Lightweight zero-dependency Node.js admin dashboard for your local or VPS ViceM server (mobile- & desktop-friendly Apple frosted-glass UI).

## Quick Start

```bash
ADMIN_PASSWORD="your-secret-password" \
VICEM_SERVER_DIR="/path/to/your/server-data" \
VICEM_SERVER_URL="http://127.0.0.1:7788" \
node server.js
```

Then open **http://localhost:30121** (or your VPS IP on port `30121`).

## Environment Variables

| Variable | Default | Description |
| --- | --- | --- |
| `PORT` | `30121` | HTTP port for the admin dashboard |
| `ADMIN_PASSWORD` | `vicem-admin` | Password required for all `/api/*` endpoints |
| `VICEM_SERVER_DIR` | `..` | Path to your ViceM server folder |
| `VICEM_SERVER_URL` | `http://127.0.0.1:7788` | ViceM game server HTTP endpoint (`/info.json`, `/players.json`) |
| `VICEM_SERVER_CFG` | `<SERVER_DIR>/server-pack.cfg` | Config file edited by the Resources panel |
| `VICEM_LOG_FILE` | `<SERVER_DIR>/server.log` | Server log file tailed in Live Logs |
| `VICEM_POSITIONS_FILE` | `<SERVER_DIR>/resources/vicem-admin/saved_positions.json` | Coordinates captured via `/savepos <name>` |
