#!/usr/bin/env python3
"""Print only timestamped, allowlisted status labels; never print raw lines or account data."""
from pathlib import Path
from datetime import datetime
import argparse
import re

PATTERNS = (
    ("welcome", "welcome: we are player"),
    ("hud_requested", "nui: page of vimp-derby:"),
    ("resource_started", "scripts: started vimp-derby ("),
    ("host_started", "nui: started the page window:"),
    ("host_connected", "nui: the page window connected"),
    ("host_lost", "nui: the page window went away"),
    ("resource_stopped", "scripts: stopped vimp-derby"),
)

def classify(lines):
    out, connected, last = [], None, None
    for line in lines:
        tm = re.match(r"^\[(\d\d:\d\d:\d\d\.\d{3})", line)
        if not tm: continue
        text = line.split("]", 1)[-1].strip()
        for label, prefix in PATTERNS:
            if not text.startswith(prefix): continue
            ts = tm[1]; h, m, s = ts.split(":"); sec, millis = s.split(".")
            now = ((int(h)*60 + int(m))*60 + int(sec))*1000 + int(millis)
            row = ts + " " + label
            if label in {"host_started","welcome"}: connected = None
            if label == "host_connected": connected = now
            if label == "host_lost":
                if connected is not None: row += f" after {(now-connected)%86400000} ms"
                connected = None
            if label.startswith("host_"): last = label
            out.append(row)
            break
    return out, last or "no_host_evidence"

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--log", type=Path, help="one explicitly chosen VI:MP client log")
    args = parser.parse_args()
    if args.log:
        target = args.log
    else:
        root = Path.home()/"Library/Application Support/VI-MP/Play"
        if not root.is_dir(): raise SystemExit("No VI-MP play directory.")
        logs = [p for p in root.glob("*/mods/vimp*.log") if p.is_file() and not p.is_symlink() and "cajanegra" not in p.name.lower()]
        if not logs: raise SystemExit("No VI-MP client log.")
        target = max(logs,key=lambda p:p.stat().st_mtime_ns)
    with target.open(encoding="utf-8",errors="replace") as f: events,status = classify(f)
    for row in events[-12:]: print(row)
    print("last recorded protocol state:", status)
    print("Visible UI, focus, and frame pacing: not measured by this log.")

if __name__=="__main__": main()
