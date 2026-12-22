#!/usr/bin/env python3
"""A per-lane summary of how the synctest bots looked in one player's game, read from that player's vimp.log.

The synctest bots (`vimp-bot --synctest`, server-data/resources/synctest) each repeat one thing a player does on
their own lane. A game watching them writes, every second, how far each copy is from its pose, how fast it was sent
and shown, how far behind it is drawn ("ent N (sync-walk): ..."), the same for each car ("car N: ..."), and a line
for each jump, getting in or out, punch and shot it played. This reads those lines back and prints one row per lane,
so a test run is a table to compare before and after a change instead of a video to watch.

    python tools/synctest_report.py vimp-Atomik0.log
    python tools/synctest_report.py --since 15:50 --until 16:05 vimp.log
    python tools/synctest_report.py --lanes carride,park --csv out.csv vimp.log

A server with `set vimp_client_logs on` keeps each player's log in client-logs/<UTC date>/ (docs/HOSTING.md), so the
logs of other players who watched the bots can be read the same way.

Flags in the last column point at what to look at; they are not a verdict (docs/SYNC-TEST-CHECKLIST.md says what
to check in the game for each lane).
"""

from __future__ import annotations

import argparse
import csv
import re
import sys
from collections import defaultdict
from dataclasses import dataclass, field

PREFIX = "sync-"

TIME = re.compile(r"^\[(\d\d):(\d\d):(\d\d)\.(\d+)")
LANE = r"\((sync-[a-z]+)\)"
ENT = re.compile(
    r"\] ent (\d+) " + LANE + r": made \| off ([\d.]+) m \(max ([\d.]+)\).*?\| sent ([\d.]+) m/s (\w+), shown (-?[\d.]+) m/s"
    r" \| (\d+) of (\d+) frames past its newest pose.*?drawn (-?\d+) ms behind"
)
POSES = re.compile(r"\] sync: player \d+ " + LANE + r": ([\d.]+) poses/s every \d+ ms, (\d+) gaps lost poses")
SHOTS = re.compile(r"\] sync: player \d+ " + LANE + r": shots (\d+) arrived, (\d+) shown .*?, (\d+) NOT shown")
IN_CAR = re.compile(r"\] (sync-[a-z]+): in vehicle (\d+), seat")
CAR = re.compile(
    r"\] car (\d+): off its pose ([\d.]+) m \(max ([\d.]+)\) across.*?; ([\d.]+) m/s; on all wheels (\d+)%, "
    r"left alone \(still\) (\d+)%, rotation written (\d+)%"
)
PLACED = re.compile(r"\] player \d+ " + LANE + r": [\d.]+ m off, placed")
JUMP_PLAYED = re.compile(r"\] jump: player \d+ " + LANE + r" way \d+ played")
JUMP_FLAT = re.compile(r"\] jump: player \d+ " + LANE + r" way \d+ followed the height")
LEAVE_START = re.compile(r"\] leave anim: player \d+ " + LANE + r" TASK_LEAVE_VEHICLE")
LEAVE_OUT = re.compile(r"\] leave anim: player \d+ " + LANE + r" out with the animation after (\d+) ms")
BACK_IN = re.compile(r"\] enter anim: player \d+ " + LANE + r" got back in after")
SAT = re.compile(r"\] enter anim: player \d+ " + LANE + r" sat down")
TELEPORT = re.compile(r"\] player \d+ " + LANE + r": teleported")
MELEE = re.compile(r"\] melee: player \d+ " + LANE + r" fights")


def minutes(line: str) -> float | None:
    m = TIME.match(line)
    if not m:
        return None
    h, mi, s = int(m.group(1)), int(m.group(2)), int(m.group(3))
    return h * 60 + mi + s / 60


def hhmm(text: str) -> float:
    parts = [int(p) for p in text.split(":")]
    while len(parts) < 3:
        parts.append(0)
    return parts[0] * 60 + parts[1] + parts[2] / 60


@dataclass
class Lane:
    name: str
    seconds: int = 0
    off: list[float] = field(default_factory=list)
    off_max: float = 0.0
    speed_gap: list[float] = field(default_factory=list)
    top_sent: float = 0.0
    past: int = 0
    frames: int = 0
    behind: list[int] = field(default_factory=list)
    poses: list[float] = field(default_factory=list)
    gaps: int = 0
    placed: int = 0
    jumps: int = 0
    jumps_flat: int = 0
    leaves: int = 0
    leave_ms: list[int] = field(default_factory=list)
    back_in: int = 0
    sat: int = 0
    teleports: int = 0
    melee: int = 0
    shots: tuple[int, int, int] = (0, 0, 0)
    car_seconds: int = 0
    car_off: list[float] = field(default_factory=list)
    car_off_max: float = 0.0
    car_wheels: list[int] = field(default_factory=list)
    car_rot: list[int] = field(default_factory=list)
    still_seconds: int = 0
    still_off: list[float] = field(default_factory=list)
    still_rot: list[int] = field(default_factory=list)
    still_alone: list[int] = field(default_factory=list)
    car_was_still: bool = False


def avg(xs) -> float:
    return sum(xs) / len(xs) if xs else 0.0


def p95(xs) -> float:
    """The 95th percentile: the largest values aside, such as the second the bots are lined up again (they jump to
    the new spot, and their copies are put there)."""
    if not xs:
        return 0.0
    ys = sorted(xs)
    return ys[min(len(ys) - 1, int(0.95 * len(ys)))]


def read(paths, since, until, only) -> dict[str, Lane]:
    lanes: dict[str, Lane] = {}
    car_lane: dict[str, str] = {}

    def lane(name: str) -> Lane | None:
        short = name[len(PREFIX):]
        if only and short not in only:
            return None
        return lanes.setdefault(short, Lane(short))

    for path in paths:
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                if "sync-" not in line and "] car " not in line:
                    continue
                t = minutes(line)
                if t is not None and ((since is not None and t < since) or (until is not None and t > until)):
                    continue
                if m := IN_CAR.search(line):
                    car_lane[m.group(2)] = m.group(1)
                    continue
                if m := CAR.search(line):
                    owner = car_lane.get(m.group(1))
                    if owner and (ln := lane(owner)):
                        off, mx, speed = float(m.group(2)), float(m.group(3)), float(m.group(4))
                        wheels, alone, rot = int(m.group(5)), int(m.group(6)), int(m.group(7))
                        ln.car_seconds += 1
                        ln.car_off.append(off)
                        ln.car_off_max = max(ln.car_off_max, mx)
                        ln.car_wheels.append(wheels)
                        ln.car_rot.append(rot)
                        # Standing: from its second still second on (the first still second's numbers still hold
                        # the braking).
                        still = speed < 0.05
                        if still and ln.car_was_still:
                            ln.still_seconds += 1
                            ln.still_off.append(off)
                            ln.still_rot.append(rot)
                            ln.still_alone.append(alone)
                        ln.car_was_still = still
                    continue
                if m := ENT.search(line):
                    if ln := lane(m.group(2)):
                        ln.seconds += 1
                        ln.off.append(float(m.group(3)))
                        ln.off_max = max(ln.off_max, float(m.group(4)))
                        ln.top_sent = max(ln.top_sent, float(m.group(5)))
                        shown = float(m.group(7))
                        if shown >= 0:
                            ln.speed_gap.append(abs(float(m.group(5)) - shown))
                        ln.past += int(m.group(8))
                        ln.frames += int(m.group(9))
                        ln.behind.append(int(m.group(10)))
                    continue
                for rx, what in (
                    (POSES, "poses"), (SHOTS, "shots"), (PLACED, "placed"), (JUMP_PLAYED, "jumps"),
                    (JUMP_FLAT, "jumps_flat"), (LEAVE_OUT, "leave_out"), (LEAVE_START, "leaves"),
                    (BACK_IN, "back_in"), (SAT, "sat"), (TELEPORT, "teleports"), (MELEE, "melee"),
                ):
                    m = rx.search(line)
                    if not m or not (ln := lane(m.group(1))):
                        continue
                    if what == "poses":
                        ln.poses.append(float(m.group(2)))
                        ln.gaps = max(ln.gaps, int(m.group(3)))
                    elif what == "shots":
                        ln.shots = (int(m.group(2)), int(m.group(3)), int(m.group(4)))
                    elif what == "leave_out":
                        ln.leave_ms.append(int(m.group(2)))
                    else:
                        setattr(ln, what, getattr(ln, what) + 1)
                    break
    return lanes


def flags(ln: Lane) -> str:
    out = []
    # Drawn `behind` ms in the past, a copy is that far behind its newest pose at its speed: only more than that
    # and 1.5 m is worth a look.
    lag = ln.top_sent * avg(ln.behind) / 1000
    if p95(ln.off) > lag + 1.5:
        out.append(f"off {p95(ln.off):.1f} m (95%; {lag:.1f} m from the delay)")
    if ln.placed:
        out.append(f"put back {ln.placed}x")
    if ln.frames and ln.past / ln.frames > 0.2:
        out.append(f"{100 * ln.past / ln.frames:.0f}% frames past newest pose")
    if ln.back_in:
        out.append(f"got back in {ln.back_in}x")
    if ln.shots[2]:
        out.append(f"{ln.shots[2]} shots not shown")
    if ln.still_seconds >= 5:
        if p95(ln.still_off) > 0.3:
            out.append(f"standing car off {p95(ln.still_off):.2f} m (95%)")
        if avg(ln.still_rot) > 5:
            out.append(f"standing car rotation written {avg(ln.still_rot):.0f}%")
    if ln.car_wheels and avg(ln.car_wheels) < 80:
        out.append(f"car on all wheels {avg(ln.car_wheels):.0f}%")
    return "; ".join(out)


COLUMNS = [
    ("lane", lambda l: l.name),
    ("s", lambda l: l.seconds),
    ("off avg m", lambda l: f"{avg(l.off):.2f}"),
    ("off 95% m", lambda l: f"{p95(l.off):.2f}"),
    ("off max m", lambda l: f"{l.off_max:.2f}"),
    ("speed gap m/s", lambda l: f"{avg(l.speed_gap):.2f}"),
    ("behind ms", lambda l: f"{avg(l.behind):.0f}"),
    ("poses/s", lambda l: f"{avg(l.poses):.1f}" if l.poses else ""),
    ("put back", lambda l: l.placed),
    ("jumps", lambda l: f"{l.jumps}/{l.jumps_flat}" if l.jumps or l.jumps_flat else ""),
    ("out ms", lambda l: f"{l.leaves}x {avg(l.leave_ms):.0f}" if l.leaves else ""),
    ("shots", lambda l: "{}/{}/{}".format(*l.shots) if any(l.shots) else ""),
    ("car off m", lambda l: f"{avg(l.car_off):.2f}/{l.car_off_max:.2f}" if l.car_seconds else ""),
    ("car rot %", lambda l: f"{avg(l.car_rot):.0f}" if l.car_seconds else ""),
    ("standing car", lambda l: f"{l.still_seconds}s {p95(l.still_off):.2f}m {avg(l.still_rot):.0f}%"
     if l.still_seconds else ""),
    ("look at", flags),
]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("logs", nargs="+", help="vimp.log files of a game that watched the bots")
    ap.add_argument("--since", help="from this time of the log (HH:MM or HH:MM:SS)")
    ap.add_argument("--until", help="up to this time of the log")
    ap.add_argument("--lanes", help="only these lanes, comma-separated (walk,carride,park...)")
    ap.add_argument("--csv", help="also write the table to this CSV file")
    a = ap.parse_args()
    only = set(a.lanes.split(",")) if a.lanes else None
    lanes = read(a.logs, hhmm(a.since) if a.since else None, hhmm(a.until) if a.until else None, only)
    if not lanes:
        print("no synctest bot drawn in these logs (no 'ent N (sync-...): made' or 'car N:' line of a bot's car)", file=sys.stderr)
        return 1
    rows = [[str(get(ln)) for _, get in COLUMNS] for ln in sorted(lanes.values(), key=lambda l: l.name)]
    heads = [h for h, _ in COLUMNS]
    print("| " + " | ".join(heads) + " |")
    print("|" + "|".join("---" for _ in heads) + "|")
    for r in rows:
        print("| " + " | ".join(r) + " |")
    print()
    print("off: copy to its pose, per second (avg, 95th percentile, max). speed gap: sent against shown. behind: how far in the past it")
    print("is drawn. jumps: played / followed the height. out ms: times it got out, avg ms to be out. shots: arrived /")
    print("shown / not shown. car off: avg / max. standing car: seconds its car stood still, its off then (95%), rotation")
    print("written then (a parked car should stay under 0.3 m and near 0 %).")
    if a.csv:
        with open(a.csv, "w", newline="", encoding="utf-8") as f:
            w = csv.writer(f)
            w.writerow(heads)
            w.writerows(rows)
    return 0


if __name__ == "__main__":
    sys.exit(main())
