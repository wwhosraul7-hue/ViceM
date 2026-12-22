#!/usr/bin/env python3
"""Offline coverage accounting; never launches the game or decides live outcomes."""
import argparse
import hashlib
import json
import sys
from collections import Counter
from datetime import datetime, timezone
from pathlib import Path


class Invalid(ValueError):
    pass


def expect(condition, where, message):
    if not condition:
        raise Invalid(f"{where}: {message}")


def string(value, where):
    expect(isinstance(value, str) and bool(value.strip()), where, "expected nonempty string")
    return value


def obj(value, where):
    expect(isinstance(value, dict), where, "expected object")
    return value


def array(value, where):
    expect(isinstance(value, list), where, "expected array")
    return value


def no_duplicate_keys(pairs):
    result = {}
    for key, value in pairs:
        expect(key not in result, key, "duplicate JSON key")
        result[key] = value
    return result


def read_json(path):
    try:
        with path.open(encoding="utf-8") as handle:
            return obj(json.load(handle, object_pairs_hook=no_duplicate_keys), str(path))
    except (OSError, UnicodeError, ValueError) as exc:
        raise Invalid(f"{path}: {exc}") from exc


def string_set(value, where):
    items = [string(v, where) for v in array(value, where)]
    expect(len(items) == len(set(items)), where, "duplicate entry")
    return set(items)


def load_matrix(path):
    matrix = read_json(path)
    source = obj(matrix.get("source"), "source")
    for field in ["url", "revision"]:
        string(source.get(field), f"source.{field}")
    cases = {}
    for c in array(matrix.get("cases"), "cases"):
        case = obj(c, "case")
        cid = string(case.get("id"), "case.id")
        expect(cid not in cases, cid, "duplicate case ID")
        for field in ["area", "title", "published_status"]:
            string(case.get(field), f"{cid}.{field}")
        if "bot_stimulus" in case:
            stimulus = obj(case["bot_stimulus"], f"{cid}.bot_stimulus")
            string(stimulus.get("scenario"), f"{cid}.bot_stimulus.scenario")
            expect(stimulus.get("state") in ("planned", "implemented"), cid,
                   "bot_stimulus.state must be planned or implemented")
        checks = {}
        for t in array(case.get("checks"), f"{cid}.checks"):
            check = obj(t, f"{cid}.check")
            tid = string(check.get("id"), f"{cid}.check.id")
            ref = f"{cid}/{tid}"
            expect(tid not in checks, ref, "duplicate check ID")
            expect(check.get("mode") in ("manual", "automated"), ref, "mode must be manual or automated")
            expect(check.get("state") in ("planned", "implemented"), ref, "state must be planned or implemented")
            criteria = check.get("criteria")
            if isinstance(criteria, list):
                expect(bool(string_set(criteria, f"{ref}.criteria")), ref, "empty criteria")
            else:
                string(criteria, f"{ref}.criteria")
            expect(bool(string_set(check.get("evidence"), f"{ref}.evidence")), ref, "specify required evidence")
            if "scenario" in check:
                string(check["scenario"], f"{ref}.scenario")
            checks[tid] = check
        cases[cid] = {"case": case, "checks": checks}
    expect(bool(cases), "cases", "inventory is empty")
    if "count" in source:
        expect(type(source["count"]) is int and source["count"] == len(cases), "source.count",
               f"inventory has {len(cases)} cases")
    return source, cases


def timestamp(value, where):
    raw = string(value, where)
    try:
        parsed = datetime.fromisoformat(raw.replace("Z", "+00:00"))
        expect(parsed.tzinfo is not None, where, "timestamp must include timezone")
        return parsed
    except ValueError as exc:
        raise Invalid(f"{where}: invalid timezone-aware ISO 8601 timestamp {raw!r}") from exc


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def load_run(path, source, cases):
    run = read_json(path)
    rid = string(run.get("run_id"), f"{path}.run_id")
    expect(run.get("matrix_revision") == source["revision"], rid, "matrix revision does not match")
    started = timestamp(run.get("started_at"), f"{rid}.started_at")
    target = obj(run.get("target"), f"{rid}.target")
    for field in ["client", "server", "bot", "profile"]:
        string(target.get(field), f"{rid}.target.{field}")
    artifacts = obj(run.get("artifacts"), f"{rid}.artifacts")
    base = path.parent.resolve()
    seen_paths = set()
    for key, value in artifacts.items():
        kind = string(key, f"{rid}.artifact kind")
        artifact = obj(value, f"{rid}.{kind}")
        rel = Path(string(artifact.get("path"), f"{rid}.{kind}.path"))
        actual = (base / rel).resolve()
        expect(not rel.is_absolute() and actual.is_relative_to(base), rid, f"{kind} must be inside the run directory")
        expect(actual not in seen_paths, rid, "each artifact kind must use a different file")
        seen_paths.add(actual)
        try:
            expect(actual.is_file() and actual.stat().st_size > 0, rid, f"artifact {kind} is missing or empty")
            sha = string(artifact.get("sha256"), f"{rid}.{kind}.sha256").lower()
            expect(digest(actual) == sha, rid, f"artifact {kind} SHA-256 mismatch")
        except OSError as exc:
            raise Invalid(f"{rid}: cannot read {kind}: {exc}") from exc
    results = {}
    for r in array(run.get("results"), f"{rid}.results"):
        result = obj(r, f"{rid}.result")
        cid = string(result.get("case_id"), f"{rid}.result.case_id")
        tid = string(result.get("check_id"), f"{rid}.result.check_id")
        ref = cid, tid
        expect(cid in cases and tid in cases[cid]["checks"], rid, f"unknown check {cid}/{tid}")
        expect(ref not in results, rid, f"duplicate check {cid}/{tid}")
        check = cases[cid]["checks"][tid]
        verdict = result.get("verdict")
        expect(verdict in ("pass", "fail", "inconclusive", "skipped"), rid, f"{cid}/{tid}: invalid verdict")
        refs = string_set(result.get("artifacts", []), f"{rid}.{cid}/{tid}.artifacts")
        expect(refs <= artifacts.keys(), rid, f"{cid}/{tid}: result references absent artifacts")
        if verdict in ("pass", "fail"):
            expect(check["state"] == "implemented", rid, f"{cid}/{tid}: cannot judge a planned check")
            needed = set(check["evidence"])
            expect(needed <= refs, rid, f"{cid}/{tid}: missing required artifacts: {', '.join(sorted(needed - refs))}")
            string(result.get("reviewer"), f"{rid}.{cid}/{tid}.reviewer")
        string(result.get("notes"), f"{rid}.{cid}/{tid}.notes")
        results[ref] = result
    return {"run_id": rid, "started_at": started, "target": target, "results": results}


def fraction(numerator, denominator):
    return {"count": numerator, "total": denominator, "percent": round(100 * numerator / denominator, 2)
            if denominator else None}


def summarize(rows):
    total = len(rows)
    cnt = Counter(row["verdict"] for row in rows)
    automatic = sum(row["has_automated_check"] for row in rows)
    fully_automatic = sum(row["fully_automatable"] for row in rows)
    implemented = sum(row["checks_implemented"] for row in rows)
    automatic_checks = [check for row in rows for check in row["checks"] if check["mode"] == "automated"]
    judged = cnt["pass"] + cnt["fail"]
    return {
        "mapped": fraction(total - cnt["unmapped"], total),
        "implemented_stimuli": fraction(sum(row["implemented_stimulus"] for row in rows), total),
        "has_automated_check": fraction(automatic, total),
        "fully_automatable": fraction(fully_automatic, total),
        "implemented": fraction(implemented, total),
        "automated_checks_implemented": fraction(
            sum(check["state"] == "implemented" for check in automatic_checks), len(automatic_checks)
        ),
        "verified": fraction(judged, total),
        "passed": fraction(cnt["pass"], total),
        "passed_among_verified": fraction(cnt["pass"], judged),
        "verdicts": {name: cnt[name] for name in ("pass", "fail", "inconclusive", "not_run", "unmapped")},
    }


def report_group(cases, runs):
    # Keep all required checks for a case together in the same run. Partial
    # attempts cannot be combined to manufacture a passing run.
    ordered = sorted(runs, key=lambda r: (r["started_at"], r["run_id"]), reverse=True)
    rows = []
    for cid, info in cases.items():
        checks = info["checks"]
        run = next((r for r in ordered if any((cid, tid) in r["results"] for tid in checks)), None)
        observations = []
        for tid, check in checks.items():
            result = run["results"].get((cid, tid)) if run else None
            observations.append({**check, "verdict": result["verdict"] if result else "not_run",
                                 "result": result})
        outcomes = {check["verdict"] for check in observations}
        if not checks:
            verdict = "unmapped"
        elif "fail" in outcomes:
            verdict = "fail"
        elif outcomes == {"pass"}:
            verdict = "pass"
        elif run:
            verdict = "inconclusive"
        else:
            verdict = "not_run"
        rows.append({
            "id": cid,
            "area": info["case"]["area"],
            "title": info["case"]["title"],
            "published_status": info["case"]["published_status"],
            "bot_stimulus": info["case"].get("bot_stimulus"),
            "implemented_stimulus": info["case"].get("bot_stimulus", {}).get("state") == "implemented",
            "verdict": verdict,
            "selected_run": run["run_id"] if run else None,
            "has_automated_check": any(c["mode"] == "automated" for c in checks.values()),
            "fully_automatable": bool(checks) and all(c["mode"] == "automated" for c in checks.values()),
            "checks_implemented": bool(checks) and all(c["state"] == "implemented" for c in checks.values()),
            "checks": observations,
        })
    areas = sorted({row["area"] for row in rows})
    return {"metrics": summarize(rows),
            "areas": {area: summarize([row for row in rows if row["area"] == area]) for area in areas},
            "cases": rows}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--matrix", required=True, type=Path)
    for_command = parser.add_subparsers(dest="command", required=True)
    for name in ("list", "plan", "validate", "report", "init-run"):
        command = for_command.add_parser(name)
        if name in ("list", "plan"):
            command.add_argument("--case", help="select exact case ID")
        if name in ("validate", "report"):
            command.add_argument("--run", type=Path, action="append", default=[], help="repeat for each run manifest")
        if name == "init-run":
            for field in ("run-id", "client", "server", "bot", "profile"):
                command.add_argument(f"--{field}", required=True)
            command.add_argument("--started-at", help="timezone-aware ISO 8601; default current UTC time")
        if name == "report":
            command.add_argument("--json", action="store_true", help="output detailed JSON to standard output")
    args = parser.parse_args(argv)
    try:
        source, cases = load_matrix(args.matrix)
        if args.command in ("list", "plan"):
            if args.case is not None:
                expect(args.case in cases, args.case, "unknown case")
                cases = {args.case: cases[args.case]}
            if args.command == "list":
                for cid, info in cases.items():
                    case = info["case"]
                    print(f"{cid}\t{case['area']}\t{case['published_status']}\t{case['title']}")
            else:
                print(json.dumps({"source": source, "cases": [info["case"] for info in cases.values()]},
                                 ensure_ascii=False, indent=2))
            return 0
        if args.command == "init-run":
            started = timestamp(args.started_at, "started_at") if args.started_at else datetime.now(timezone.utc)
            print(json.dumps({
                "run_id": string(args.run_id, "run_id"),
                "matrix_revision": source["revision"],
                "started_at": started.isoformat(),
                "target": {field: string(getattr(args, field), field) for field in ("client", "server", "bot", "profile")},
                "artifacts": {},
                "results": [],
            }, ensure_ascii=False, indent=2))
            return 0
        runs = [load_run(file, source, cases) for file in args.run]
        expect(len({r["run_id"] for r in runs}) == len(runs), "runs", "duplicate run_id")
        if args.command == "validate":
            print(f"OK: {len(cases)} cases, {len(runs)} run manifests, {sum(len(r['results']) for r in runs)} check results")
            return 0
        groups = {}
        for run in runs:
            key = json.dumps(run["target"], sort_keys=True)
            groups.setdefault(key, []).append(run)
        report = {"source": source, "groups": [
            {"target": json.loads(key), **report_group(cases, group)}
            for key, group in sorted(groups.items())
        ] or [{"target": None, **report_group(cases, [])}]}
        if args.json:
            print(json.dumps(report, ensure_ascii=False, indent=2))
        else:
            for group in report["groups"]:
                print(f"Target: {json.dumps(group['target'], ensure_ascii=False) if group['target'] else 'no run evidence'}")
                metrics = group["metrics"]
                for key, value in metrics.items():
                    if key == "verdicts":
                        print("  " + ", ".join(f"{v}={n}" for v, n in value.items()))
                    else:
                        pct = f"{value['percent']:.2f}%" if value["percent"] is not None else "n/a"
                        print(f"  {key}: {value['count']}/{value['total']} ({pct})")
        return 0
    except Invalid as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
