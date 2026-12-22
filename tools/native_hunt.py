#!/usr/bin/env python3
"""Find which GTA VI natives an action uses, from ViceHook's native tracer (docs/NATIVE-HUNT.md).

ViceHook hooks every native handler and, from its console (the key left of 1), logs the game scripts' own calls to
ViceTrace.log beside ViceHook.dll:
  trace count 10     counts every native's calls for 10 s (do the action meanwhile)
  trace 0xID         logs each distinct call of that native: arguments, result, script thread
This tool reads that log:

  python tools/native_hunt.py counts ViceTrace.log
      the count sessions in the log, numbered
  python tools/native_hunt.py diff ViceTrace.log --base 1 --action 2 [--run ViceConsole.run]
      the natives the action used that the base (standing still) did not, or used far more; unnamed ones first.
      --run writes `trace 0xID` lines for the unnamed ones: put the file beside ViceHook.dll and ViceHook runs it
      (it runs ViceConsole.run each time the file changes), then do the action again to log their arguments.
  python tools/native_hunt.py calls ViceTrace.log [--native NAME_OR_ID]
      the traced calls, by native: how many distinct calls, from which script threads, a few examples

Names, parameters and confidence come from ViceHook's data/natives-<build>.json (--vicehook, default ../vicehook)
and the names VI:MP found itself (tools/natives_vimp_names.json). A name found this way goes into
natives_vimp_names.json with how it was found.
"""
import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LINE = re.compile(r"^\[(\d\d:\d\d:\d\d\.\d{3})\] (.*)$")
COUNT_HEAD = re.compile(r"count over ([\d.]+) s: (\d+) calls by game scripts to (\d+) natives")
COUNT_ROW = re.compile(r"^\s*(\d+)\s+([\d.]+)/s\s+(\S+)\s*$")
CALL = re.compile(r"^thread (-?\d+)\s+(\S+?)\((.*?)\)(?: -> (.*))?$")


def load_db(vicehook: Path):
    """id (int) -> {name, params, ret, confidence}; name -> id."""
    by_id, by_name = {}, {}
    files = sorted((vicehook / "data").glob("natives-*.json"))
    if files:
        for name, v in json.loads(files[-1].read_text(encoding="utf-8"))["natives"].items():
            nid = int(v["id"], 16)
            by_id[nid] = {"name": name, "params": v.get("params") or [], "ret": v.get("ret"),
                          "confidence": v.get("confidence", "")}
            by_name[name.upper()] = nid
    else:
        print(f"note: no data/natives-*.json in {vicehook}: names and confidence are not shown (--vicehook)",
              file=sys.stderr)
    ours = json.loads((ROOT / "tools" / "natives_vimp_names.json").read_text(encoding="utf-8"))["natives"]
    for sid, v in ours.items():
        nid = int(sid, 16)
        e = by_id.setdefault(nid, {"params": v.get("params") or [], "ret": None})
        e.update({"name": v["name"], "confidence": "vimp"})
        by_name[v["name"].upper()] = nid
    return by_id, by_name


def native_id(token, by_name):
    """A log's native token (NAME or _0x<hash>) -> id, or None."""
    t = token.upper()
    if t.startswith("_0X"):
        try:
            return int(t[1:], 16)
        except ValueError:
            pass
    return by_name.get(t)


def unnamed(nid, by_id):
    e = by_id.get(nid)
    return e is None or e.get("confidence") == "unnamed" or e["name"].upper().startswith("_0X")


def describe(nid, token, by_id):
    e = by_id.get(nid) if nid is not None else None
    if not e:
        return token, "?", ""
    return e["name"], e.get("confidence", ""), ", ".join(e["params"])


def read_log(path: Path):
    lines = []
    for raw in path.read_text(encoding="utf-8", errors="replace").splitlines():
        m = LINE.match(raw)
        if m:
            lines.append((m.group(1), m.group(2)))
    return lines


def sessions(lines):
    """The count sessions: [{at, secs, total, rates: {token: calls per second}}]."""
    out, cur = [], None
    for at, text in lines:
        h = COUNT_HEAD.match(text)
        if h:
            cur = {"at": at, "secs": float(h.group(1)), "total": int(h.group(2)), "rates": {}}
            out.append(cur)
            continue
        r = COUNT_ROW.match(text)
        if r and cur is not None:  # the rows follow their head line
            cur["rates"][r.group(3)] = float(r.group(2))
        else:
            cur = None
    return out


def cmd_counts(args, by_id, by_name):
    ss = sessions(read_log(Path(args.log)))
    if not ss:
        print("no count sessions in the log: run `trace count 10` in ViceHook's console")
        return
    for i, s in enumerate(ss, 1):
        n_un = sum(1 for t in s["rates"] if unnamed(native_id(t, by_name), by_id))
        print(f"{i:3}  {s['at']}  {s['secs']:5.1f} s  {len(s['rates']):5} natives ({n_un} unnamed), "
              f"{s['total'] / s['secs']:9.0f} calls/s")


def cmd_diff(args, by_id, by_name):
    ss = sessions(read_log(Path(args.log)))
    for k in (args.base, args.action):
        if not 1 <= k <= len(ss):
            sys.exit(f"session {k} is not in the log ({len(ss)} sessions: see `counts`)")
    base, act = ss[args.base - 1]["rates"], ss[args.action - 1]["rates"]
    rows = []
    for tok, rate in act.items():
        b = base.get(tok, 0.0)
        if b and rate < b * args.ratio:
            continue
        nid = native_id(tok, by_name)
        rows.append((unnamed(nid, by_id), b == 0.0, rate, b, tok, nid))
    # Unnamed first, then the ones the base never called, then by rate (rare calls are the telling ones: lowest first).
    rows.sort(key=lambda r: (not r[0], not r[1], r[2]))
    print(f"session {args.action} ({ss[args.action - 1]['at']}) against base {args.base} "
          f"({ss[args.base - 1]['at']}): {len(rows)} natives new or {args.ratio:g}x more often")
    print(f"{'calls/s':>9} {'base/s':>9}  {'confidence':<16} native (params)")
    for un, new, rate, b, tok, nid in rows[: args.top]:
        name, conf, params = describe(nid, tok, by_id)
        idtxt = f"  0x{nid:016X}" if nid is not None and not tok.upper().startswith("_0X") and un else ""
        print(f"{rate:9.1f} {('-' if new else f'{b:.1f}'):>9}  {conf:<16} {name}({params}){idtxt}")
    if len(rows) > args.top:
        print(f"... {len(rows) - args.top} more (--top)")
    if args.run:
        ids = [nid for un, _, _, _, _, nid in rows if un and nid is not None][: args.max_trace]
        text = "# Written by tools/native_hunt.py: logs the arguments of the natives session "
        text += f"{args.action} used and session {args.base} did not.\n# Do the action again, then type `untrace`.\n"
        text += "".join(f"trace 0x{nid:016X}\n" for nid in ids)
        Path(args.run).write_text(text, encoding="utf-8")
        print(f"{args.run}: {len(ids)} `trace` lines (put it beside ViceHook.dll)")


def cmd_calls(args, by_id, by_name):
    want = native_id(args.native, by_name) if args.native else None
    per = {}
    for _, text in read_log(Path(args.log)):
        m = CALL.match(text)
        if not m:
            continue
        thread, tok, argtxt, ret = m.groups()
        nid = native_id(tok, by_name)
        if want is not None and nid != want:
            continue
        e = per.setdefault(tok, {"n": 0, "threads": set(), "examples": [], "nid": nid})
        e["n"] += 1
        e["threads"].add(thread)
        if len(e["examples"]) < args.examples:
            e["examples"].append(f"({argtxt})" + (f" -> {ret}" if ret else ""))
    if not per:
        print("no traced calls in the log: run `trace NAME` or `trace 0xID` in ViceHook's console first")
        return
    for tok, e in sorted(per.items(), key=lambda kv: (not unnamed(kv[1]["nid"], by_id), -kv[1]["n"])):
        name, conf, params = describe(e["nid"], tok, by_id)
        print(f"{name}({params})  [{conf}]  {e['n']} distinct calls, threads {', '.join(sorted(e['threads']))}")
        for x in e["examples"]:
            print(f"    {x}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--vicehook", default=str(ROOT.parent / "vicehook"), help="ViceHook checkout with data/natives-*.json")
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("counts", help="list the count sessions")
    c.add_argument("log")
    d = sub.add_parser("diff", help="natives an action used that the base did not")
    d.add_argument("log")
    d.add_argument("--base", type=int, required=True, help="session number standing still (see counts)")
    d.add_argument("--action", type=int, required=True, help="session number doing the action")
    d.add_argument("--ratio", type=float, default=3.0, help="also list natives called this many times more often")
    d.add_argument("--top", type=int, default=60)
    d.add_argument("--run", help="write a ViceConsole.run that traces the unnamed ones")
    d.add_argument("--max-trace", type=int, default=100, help="at most this many `trace` lines (ViceHook takes 1000)")
    k = sub.add_parser("calls", help="the traced calls, by native")
    k.add_argument("log")
    k.add_argument("--native", help="only this one (NAME or 0xID)")
    k.add_argument("--examples", type=int, default=4)
    args = ap.parse_args()
    by_id, by_name = load_db(Path(args.vicehook))
    {"counts": cmd_counts, "diff": cmd_diff, "calls": cmd_calls}[args.cmd](args, by_id, by_name)


if __name__ == "__main__":
    main()
