#!/usr/bin/env python3
"""Generates VI:MP's native & scripting reference catalogs from the real source files.

Sources (no binary RVAs or game code are ever emitted):
  - ViceHook's data/natives-<build>.json (ScriptHook VI NativeDB, CC BY 4.0)
  - tools/natives_vimp_names.json (names discovered or corrected by VI:MP, applied by tools/natives_vimp.py)
  - client/natives_fivem.inc (cross-check against what vimp.asi actually exposes)
  - tools/vimp_api_docs.json (curated CFX / VI:MP server+client+shared API, events & key native notes)
  - server/src/prelude.lua & prelude_compat.lua (completeness check against all Lua globals)

Outputs:
  - docs/natives-named.json     CFX/VI:MP API + built-in events + all named GTA VI natives
  - docs/natives-unnamed.json   All unnamed N_0x<hash> GTA VI natives (lazy-loaded by vimp.app/natives)
  - docs/NATIVES.md             Markdown guide & namespace breakdown
  - (optional) --web <dir>      Copies JSON catalogs into <dir>/public/data/

Usage:
    python tools/gen_docs_catalog.py [--vicehook ../vicehook] [--web ../cf-workers-repos/web-res]
"""
import argparse
import collections
import datetime
import json
import pathlib
import re
import sys

import natives_vimp

ROOT = pathlib.Path(__file__).resolve().parent.parent

CONF_TIER = {
    "vimp": "vimp",
    "verified-high": "verified",
    "verified-medium": "verified",
    "verified-descriptive": "verified",
    "verified-deny": "verified",
    "corroborated": "corroborated",
    "inferred-high": "inferred",
    "inferred-medium": "inferred",
    "guide": "guide",
    "guide-order-conflict": "conflict",
    "unnamed": "unnamed",
}


def pascal(name: str) -> str:
    return "".join(p[:1].upper() + p[1:].lower() for p in name.split("_") if p)


def load_prelude_globals() -> dict[str, set[str]]:
    """Parses top-level public globals from prelude.lua and prelude_compat.lua for completeness checks."""
    found: dict[str, set[str]] = collections.defaultdict(set)
    for rel in ("server/src/prelude.lua", "server/src/prelude_compat.lua"):
        side = "shared"
        for line in (ROOT / rel).read_text(encoding="utf-8").splitlines():
            s = line.strip()
            if line.startswith("if IS_SERVER then"):
                side = "server"
            elif line.startswith("if not IS_SERVER then"):
                side = "client"
            elif line.startswith("else") and side in ("server", "client"):
                side = "client" if side == "server" else "server"
            elif line.startswith("end"):
                side = "shared"
            if s.startswith(("local ", "--", "function __vimp", "__vimp")):
                continue
            m = re.match(r"^\s*function\s+([\w.]+)\(", line)
            if m:
                found[m.group(1)].add(side)
                continue
            m = re.match(r"^\s*([A-Z][\w.]*)\s*=", line)
            if m and not s.startswith(("if ", "for ", "while ", "return ", "elseif ")):
                found[m.group(1)].add(side)
    return found


def check_cfx_coverage(api_docs: dict, prelude_globals: dict[str, set[str]]) -> list[str]:
    documented = set()
    for item in api_docs["cfx"]:
        documented.add(item["name"])
        for alias in item.get("aliases", []):
            documented.add(alias)
    # Ignore pure table namespaces that are documented via their methods
    ignore = {"Citizen", "Player", "Entity", "GlobalState", "LocalPlayer"}
    missing = sorted(g for g in prelude_globals if g not in documented and g not in ignore)
    return missing


def load_inc_names() -> dict[str, int]:
    inc_path = ROOT / "client" / "natives_fivem.inc"
    out = {}
    for m in re.finditer(r'^\{"([^"]+)",\s*0x([0-9A-Fa-f]+)ull', inc_path.read_text(encoding="utf-8"), re.M):
        out[m.group(1)] = int(m.group(2), 16)
    return out


def build_catalogs(vh_dir: pathlib.Path) -> tuple[dict, list, str]:
    db_files = sorted((vh_dir / "data").glob("natives-*.json"))
    if not db_files:
        sys.exit(f"No data/natives-*.json found in {vh_dir}")
    src_path = db_files[-1]
    raw_db = json.loads(src_path.read_text(encoding="utf-8"))
    build_info = raw_db.get("build", {})
    db_natives = dict(raw_db["natives"])

    natives_vimp.apply(db_natives, src_path.name)

    api_docs = json.loads((ROOT / "tools" / "vimp_api_docs.json").read_text(encoding="utf-8"))
    prelude_globals = load_prelude_globals()
    missing_cfx = check_cfx_coverage(api_docs, prelude_globals)
    if missing_cfx:
        print(f"WARNING: undocumented prelude globals: {', '.join(missing_cfx)}", file=sys.stderr)

    client_wrappers = {
        item["name"]
        for item in api_docs["cfx"]
        if item["side"] in ("client", "shared") and item["origin"] in ("wrapper", "vimp", "fivem")
    }
    for item in api_docs["cfx"]:
        if item["side"] in ("client", "shared"):
            for al in item.get("aliases", []):
                client_wrappers.add(al)

    overrides = api_docs.get("native_overrides", {})
    inc_map = load_inc_names()

    # Same deduplication rule as tools/gen_fivem_natives.py: confirmed names win over leading-_ guesses.
    confirmed_pascal = {pascal(n) for n in db_natives if not n.startswith("_")}

    named_entries = []
    unnamed_entries = []
    ns_stats = collections.defaultdict(lambda: {"named": 0, "confirmed": 0, "guide": 0, "vimp": 0, "unnamed": 0})
    counts = collections.Counter()

    for raw_name, v in db_natives.items():
        if raw_name.startswith("_") and not raw_name.lower().startswith("_0x") and pascal(raw_name) in confirmed_pascal:
            continue
        nid_int = int(v["id"], 16)
        nid_hex = f"0x{nid_int:016X}"
        ns = v.get("namespace") or "_UNNAMED"
        ret = v.get("ret")
        params = list(v.get("params", []))
        conf_raw = v.get("confidence", "unnamed")
        conf = CONF_TIER.get(conf_raw, "unnamed")

        if raw_name.lower().startswith("_0x"):
            lua_name = f"N_0x{int(raw_name[3:], 16):016x}"
            ns_stats[ns]["unnamed"] += 1
            counts["unnamed"] += 1
            rec = {"n": lua_name, "id": nid_hex, "ns": ns, "r": ret, "p": params}
            unnamed_entries.append(rec)
        else:
            lua_name = pascal(raw_name)
            is_guide = raw_name.startswith("_")
            ns_stats[ns]["named"] += 1
            if conf == "vimp":
                ns_stats[ns]["vimp"] += 1
                counts["vimp"] += 1
                counts["confirmed"] += 1
            elif is_guide:
                ns_stats[ns]["guide"] += 1
                counts["guide"] += 1
            else:
                ns_stats[ns]["confirmed"] += 1
                counts["confirmed"] += 1
            counts["named"] += 1

            rec = {
                "n": lua_name,
                "g": raw_name,
                "id": nid_hex,
                "ns": ns,
                "r": ret,
                "p": params,
                "c": conf,
            }
            if lua_name in client_wrappers:
                rec["wrap"] = True
            if lua_name in overrides:
                rec["ov"] = overrides[lua_name]
            named_entries.append(rec)

    # Sanity check against client/natives_fivem.inc
    catalog_names = {r["n"]: int(r["id"], 16) for r in named_entries}
    catalog_names.update({r["n"]: int(r["id"], 16) for r in unnamed_entries})
    only_in_inc = set(inc_map) - set(catalog_names)
    only_in_cat = set(catalog_names) - set(inc_map)
    if only_in_inc or only_in_cat:
        print(
            f"NOTE: client/natives_fivem.inc differs from {src_path.name}: "
            f"+{len(only_in_inc)} only in inc, +{len(only_in_cat)} only in ViceHook DB",
            file=sys.stderr,
        )

    named_entries.sort(key=lambda r: (r["ns"], r["n"]))
    unnamed_entries.sort(key=lambda r: (r["ns"], r["n"]))

    namespaces_list = [
        {"name": ns, **st}
        for ns, st in sorted(ns_stats.items(), key=lambda kv: (kv[0] == "_UNNAMED", -kv[1]["named"], kv[0]))
    ]

    meta = {
        "game_build": build_info.get("version", "1.0.2.1"),
        "pe_timestamp": build_info.get("pe_timestamp", 1794606036),
        "generated_at": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d"),
        "counts": {
            "cfx": len(api_docs["cfx"]),
            "events": len(api_docs["events"]),
            "named": counts["named"],
            "confirmed": counts["confirmed"],
            "guide": counts["guide"],
            "vimp": counts["vimp"],
            "unnamed": counts["unnamed"],
            "total_game": counts["named"] + counts["unnamed"],
            "namespaces": len(namespaces_list),
        },
        "attribution": "GTA VI NativeDB from ScriptHook VI (https://github.com/modpapi/scripthook-vi), CC BY 4.0, via ViceHook. VI:MP scripting layer and docs are GPL-3.0-or-later.",
    }

    named_payload = {
        "meta": meta,
        "namespaces": namespaces_list,
        "cfx": api_docs["cfx"],
        "events": api_docs["events"],
        "natives": named_entries,
    }

    md = render_markdown(meta, namespaces_list, api_docs)
    return named_payload, unnamed_entries, md


def render_markdown(meta: dict, namespaces: list[dict], api_docs: dict) -> str:
    c = meta["counts"]
    lines = [
        "# GTA VI Natives & Scripting Reference",
        "",
        "Generated by `tools/gen_docs_catalog.py`. Do not edit by hand: re-run the generator after updating ViceHook's NativeDB, `tools/natives_vimp_names.json`, or `tools/vimp_api_docs.json`.",
        "",
        "Browse and search every function interactively at **[vimp.app/natives](https://vimp.app/natives)**.",
        "For server-side and client-side APIs, events, commands, and configuration, see [SERVER-API.md](SERVER-API.md) and [CLIENT-API.md](CLIENT-API.md).",
        "",
        "## Overview",
        "",
        f"VI:MP exposes **{c['total_game']:,}** GTA VI game natives (build `{meta['game_build']}`) to client Lua scripts, plus **{c['cfx']}** FiveM-compatible & VI:MP scripting API functions and **{c['events']}** built-in events:",
        "",
        "| Category | Count | Notes |",
        "|---|---:|---|",
        f"| CFX / VI:MP scripting API | {c['cfx']} | Server, client, and shared framework functions (`prelude.lua` / `prelude_compat.lua`) |",
        f"| Built-in events | {c['events']} | Server & client lifecycle, player, combat, entity, and NUI events |",
        f"| Confirmed GTA VI natives | {c['confirmed']:,} | Reviewed names exposed in FiveM PascalCase (`GET_ENTITY_COORDS` -> `GetEntityCoords`), including {c['vimp']} named by VI:MP |",
        f"| Guide-named GTA VI natives | {c['guide']:,} | Unreviewed community guide names (`_...` in NativeDB), also callable in PascalCase |",
        f"| Unnamed GTA VI natives | {c['unnamed']:,} | Callable as `N_0x<16-hex-id>(...)` or via `Citizen.InvokeNative(0x..., ...)` |",
        "",
        "## How GTA VI natives work in VI:MP",
        "",
        "1. **Direct PascalCase globals:** Every game native in `client/natives_fivem.inc` is lazily resolved through `_G`'s metatable on first call (`GetEntityCoords(ped, true, false)`). GTA VI names and argument lists are exposed as-is — no GTA V aliases are faked.",
        "2. **128-bit entity handles -> integers:** GTA VI uses 128-bit entity GUIDs internally. `vimp.asi` translates them transparently to small integer handles (`1, 2, ...`, `0` = invalid) just like FiveM.",
        "3. **Vectors:** CfxLua native `vector3(x, y, z)` is supported everywhere. Where a native expects a `vector3`, you may pass either a `vector3`, a `{x, y, z}` table, or three separate floats (`x, y, z`).",
        "4. **64-bit model & weapon keys:** Unlike GTA V's 32-bit hashes, GTA VI model keys are 64 bits wide. Pass them as `'0x'` + 16 hex digits (e.g. `'0x32EDCFD0174003E8'`) or as a 64-bit Lua integer. For 32-bit JOAAT hashes, pass a string (auto-hashed), `GetHashKey('...')`, or a backtick literal `` `INPUT_ENTER` ``.",
        "5. **Pointers & `Citizen.InvokeNative`:** `Citizen.InvokeNative(hash, ...)` only accepts known IDs from `client/natives_fivem.inc` (unknown IDs raise an error). Use `Citizen.PointerValueInt()`, `PointerValueIntInitialized(v)`, `PointerValueFloat()`, `PointerValueFloatInitialized(v)`, `PointerValueVector()`, or `PointerValueEntity()` (an entity written through a pointer, given back as a handle) for output pointer parameters (returned as extra Lua values), and `Citizen.ResultAsString()` for untyped string returns.",
        "6. **Sandbox guarantees:** Plain numbers passed to untyped (`any`) parameters are truncated to 32 bits and rejected (replaced with `0`) if they match committed process memory. Strings are copied into a guarded arena before passing pointers to the game.",
        "",
        "## Type codes & units",
        "",
        "| Type | Lua input / output | Units / notes |",
        "|---|---|---|",
        "| `entity` | `integer` | Translated handle (`0` = none/invalid) |",
        "| `vector3` | `vector3` (or `x, y, z`) | World coordinates in **meters** |",
        "| `int` | `integer` (32-bit) | Strings passed to `int` params are auto-hashed with JOAAT |",
        "| `uint` | `integer` or `'0x...'` string | 32-bit JOAAT hash or full 64-bit GTA VI model/item key |",
        "| `float` | `number` | Headings and entity rotations in **radians** (`math.deg(h) % 360` for degrees), distances in **meters** |",
        "| `bool` | `boolean` | `true` / `false` |",
        "| `any` | `number` / `string` / `PointerValue*` | Sandboxed untyped VM cell |",
        "",
        "## VI:MP wrappers & extensions over raw GTA VI natives",
        "",
        "Where GTA VI differs from GTA V (async spawning, 64-bit model keys, inventory weapons, MetaPed outfits, or prompt group registration), `vimp.asi` provides clean Lua APIs:",
        "",
        "| Function | Why VI:MP wraps/extends it |",
        "|---|---|",
    ]
    for item in api_docs["cfx"]:
        if item["origin"] in ("wrapper", "vimp") and item["side"] in ("client", "shared"):
            lines.append(f"| `{item['name']}` | {item['summary']} |")

    lines += [
        "| `UiPromptSetText` | Named by VI:MP (`0x62CFE87AB90C8339`). Accepts either a game label hash **or** a plain Lua string (`UiPromptSetText(p, 'Open shop')`). `vimp.asi` also registers script prompts into its frame-drawn group automatically. |",
        "",
        "## GTA VI namespaces",
        "",
        "| Namespace | Named | Confirmed | Guide (`_`) | Unnamed (`N_0x`) | Total |",
        "|---|---:|---:|---:|---:|---:|",
    ]
    for ns in namespaces:
        tot = ns["named"] + ns["unnamed"]
        lines.append(
            f"| `{ns['name']}` | {ns['named']} | {ns['confirmed'] + ns['vimp']} | {ns['guide']} | {ns['unnamed']} | {tot} |"
        )

    lines += [
        "",
        "## Confidence levels",
        "",
        "Every game native in `docs/natives-named.json` and [vimp.app/natives](https://vimp.app/natives) carries a confidence badge from the NativeDB:",
        "",
        "- **VI:MP (`vimp`):** Verified and named directly by VI:MP (`tools/natives_vimp_names.json`).",
        "- **Verified (`verified`):** Behavior verified by hand in game.",
        "- **Corroborated (`corroborated`):** Guide name corroborated by layout/sort order.",
        "- **Inferred (`inferred`):** Name inferred from layout bracket and signature.",
        "- **Guide (`guide`):** Community guide name (`_...`) without binary verification yet.",
        "- **Conflict (`conflict`):** Guide name that conflicts with layout order — test carefully.",
        "- **Unnamed (`unnamed`):** Known hash and cell signature only (`N_0x<hash>`).",
        "",
        "## Attribution & licence",
        "",
        meta["attribution"],
        "",
        "No game files, binary RVAs, or disassembled game code are included in these catalogs.",
        "",
    ]
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--vicehook", default=str(ROOT.parent / "vicehook"), help="Path to ViceHook checkout containing data/natives-*.json")
    ap.add_argument("--web", default="", help="Optional path to VI-MP/web checkout to copy public/data/*.json into")
    args = ap.parse_args()

    vh_dir = pathlib.Path(args.vicehook)
    named, unnamed, md = build_catalogs(vh_dir)

    docs_dir = ROOT / "docs"
    named_json = json.dumps(named, separators=(",", ":"), ensure_ascii=False)
    unnamed_json = json.dumps(unnamed, separators=(",", ":"), ensure_ascii=False)

    (docs_dir / "natives-named.json").write_text(named_json + "\n", encoding="utf-8")
    (docs_dir / "natives-unnamed.json").write_text(unnamed_json + "\n", encoding="utf-8")
    (docs_dir / "NATIVES.md").write_text(md, encoding="utf-8")

    c = named["meta"]["counts"]
    print(
        f"Generated docs/NATIVES.md, docs/natives-named.json ({len(named_json)//1024} KB), "
        f"docs/natives-unnamed.json ({len(unnamed_json)//1024} KB): "
        f"{c['cfx']} CFX/VI:MP, {c['events']} events, {c['named']} named + {c['unnamed']} unnamed game natives"
    )

    if args.web:
        web_data = pathlib.Path(args.web) / "public" / "data"
        web_data.mkdir(parents=True, exist_ok=True)
        (web_data / "natives-named.json").write_text(named_json + "\n", encoding="utf-8")
        (web_data / "natives-unnamed.json").write_text(unnamed_json + "\n", encoding="utf-8")
        print(f"Copied JSON catalogs to {web_data}")


if __name__ == "__main__":
    main()
