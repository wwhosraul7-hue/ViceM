"""Read an isolated lab's logs to identify the last startup stage observed."""
import argparse
import json
import re
from datetime import datetime
from pathlib import Path

ANSI = re.compile(r"\x1b\[[0-9;]*m")
LOCAL_TIME = re.compile(r"^\[(\d\d:\d\d:\d\d\.\d+)\]")
UTC_TIME = re.compile(r"^(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d+Z)")
DRAWS = re.compile(r"\b(\d+) draws/frame\b")
VIEWPORT = re.compile(r"^NUI viewport: (ordered|hidden) gamePID=\d+ gameWindowID=\d+ hostPID=\d+ panelWindowID=\d+$")


def lines(path):
    if path.is_file():
        with path.open(encoding="utf-8", errors="replace") as stream:
            yield from stream


def elapsed_local(start, end):
    return (end - start).total_seconds() % 86400 if start and end else None


def local_stamp(line):
    match = LOCAL_TIME.match(line)
    return datetime.strptime(match[1], "%H:%M:%S.%f") if match else None


def report(lab):
    hook = list(lines(lab / "mods" / "ViceHook.log"))
    hook_load = next((local_stamp(line) for line in hook if "plugin vimp.asi loaded" in line), None)
    first_tick = next((local_stamp(line) for line in hook if "plugin scripts run in game script thread" in line), None)
    client_up = None
    derby_page = joined = False
    for log in (lab / "mods").glob("vimp-*.log"):
        if log.name.endswith("-cajanegra.log"):
            continue
        for line in lines(log):
            if "VI:MP client up (" in line:
                client_up = local_stamp(line)
            joined |= "welcome: we are player" in line
            if "nui: page of vimp-derby:" in line:
                derby_page = True
    pilot_start = pilot_end = None
    peak_draws = None
    helper_started = derby_finished = cleanup_denied = native_match = False
    viewport = "not_observed"
    for raw in lines(lab / "pilot.log"):
        line = ANSI.sub("", raw)
        stamp = UTC_TIME.match(line)
        if stamp:
            pilot_end = datetime.fromisoformat(stamp[1][:-1])
            if pilot_start is None:
                pilot_start = pilot_end
        draws = DRAWS.search(line)
        if draws:
            peak_draws = max(peak_draws or 0, int(draws[1]))
        evidence = VIEWPORT.fullmatch(line.strip())
        if evidence:
            viewport = evidence[1]
        native_match |= line.startswith("NUI pilot: measured and matched the native game window")
        helper_started |= "vimp-nui-dispatch.exe was started by the game" in line
        derby_finished |= ("finish Optional(vimppack://vimp-derby/" in line
                           or "finish SwiftUI vimppack://vimp-derby/" in line)
        cleanup_denied |= "PermissionError: [Errno 1] Operation not permitted" in line
    return dict(
        plugin_loaded=hook_load is not None,
        first_tick_after_plugin_s=elapsed_local(hook_load, first_tick),
        client_up_after_plugin_s=elapsed_local(hook_load, client_up),
        pilot_log_span_s=round((pilot_end - pilot_start).total_seconds(), 3) if pilot_end and pilot_start else None,
        peak_draws_per_frame=peak_draws,
        helper_started=helper_started,
        client_joined=joined,
        native_viewport_match_logged=native_match,
        last_viewport_order=viewport,
        derby_page_announced=derby_page,
        derby_webkit_finish_logged=derby_finished,
        permission_error_logged=cleanup_denied,
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("lab", type=Path, nargs="+", help="isolated lab directories")
    for root in parser.parse_args().lab:
        print(root.name, json.dumps(report(root), sort_keys=True))
