"""VI:MP's own changes to ViceHook's NativeDB, from tools/natives_vimp_names.json. Shared by
tools/gen_fivem_natives.py and tools/gen_docs_catalog.py so both see the same names.

- "corrections": natives the NativeDB names wrongly. Each gets its right name, or goes back to unnamed
  (_0x<hash>) when "name" is null. Only add one with evidence, written in "how".
- "natives": names for natives the NativeDB leaves unnamed.
"""
import json
import pathlib

NAMES = pathlib.Path(__file__).with_name("natives_vimp_names.json")


def load():
    return json.loads(NAMES.read_text(encoding="utf-8"))


def apply(natives, src_name, ours=None):
    """Changes `natives` (name -> entry, as in ViceHook's natives-<build>.json) in place.
    Entries VI:MP named or corrected are marked confidence "vimp" with their "vimp_how"."""
    ours = ours or load()
    for nid, v in ours.get("corrections", {}).items():
        old = next((k for k, e in natives.items() if int(e["id"], 16) == int(nid, 16)), None)
        if old is None:
            raise SystemExit(f"natives_vimp_names.json: correction {nid} is not in {src_name}")
        if old != v["was"]:
            raise SystemExit(f"natives_vimp_names.json: correction {nid} is {old} in {src_name}, not {v['was']}")
        entry = dict(natives.pop(old))
        name = v["name"] or f"_0x{int(nid, 16):016X}"
        if name in natives:
            raise SystemExit(f"natives_vimp_names.json: correction {nid}: {name} is already another native")
        for key in ("namespace", "params"):
            if key in v:
                entry[key] = v[key]
        if v["name"]:
            entry["confidence"] = "vimp"
            entry["vimp_how"] = v.get("how", "")
        else:
            entry.pop("confidence", None)
        natives[name] = entry
    for name, override in ours.get("result_types", {}).items():
        entry = natives.get(name)
        if entry is None or int(entry["id"], 16) != int(override["id"], 16):
            raise SystemExit(f"natives_vimp_names.json: result override for {name} does not match {src_name}")
        natives[name] = dict(entry, ret=override["ret"])
    for nid, v in ours["natives"].items():
        unnamed = f"_0x{int(nid, 16):016X}"
        old = next((k for k in natives if k.upper() == unnamed.upper()), None)
        if old is None:
            raise SystemExit(f"natives_vimp_names.json: {nid} is not an unnamed native in {src_name}")
        entry = dict(natives.pop(old))
        entry["params"] = v.get("params", entry.get("params", []))
        if "namespace" in v:
            entry["namespace"] = v["namespace"]
        entry["confidence"] = "vimp"
        entry["vimp_how"] = v.get("how", "")
        natives[v["name"]] = entry
    return natives
