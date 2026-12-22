#!/usr/bin/env python3
"""Generate editor-only LuaLS declarations from VI:MP's scripting metadata."""
import argparse
import json
import pathlib
import re
import sys

# Keep generator execution from leaving untracked bytecode in the working tree.
sys.dont_write_bytecode = True
from gen_docs_catalog import check_cfx_coverage, load_prelude_globals

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUTPUT = ROOT / "sdk/luals"
SIDE = ("shared", "client", "server")
KEYWORDS = set("and break do else elseif end false for function goto if in local nil not or repeat return then true until while".split())
IDENT = re.compile(r"[A-Za-z_][A-Za-z_0-9]*\Z")
NATIVE = re.compile(r'^\{"([^"]+)",\s*0x([A-Fa-f\d]+)ull,\s*\'(.)\',\s*"([a-z]*)"\},', re.M)
TYPE = {
    "any": "any", "boolean": "boolean", "bool": "boolean", "entity": "VimpEntityHandle",
    "float": "number", "function": "function", "integer": "integer", "lightuserdata": "lightuserdata",
    "nil": "nil", "number": "number", "promise": "VimpPromise", "string": "string", "table": "table",
    "userdata": "userdata", "vector3": "VimpVector3",
}
# This small seed is checked against both published confidence and the client's actual Lua ABI.
# Slot args without an annotation in first-party metadata get neutral names, never guessed meanings.
NATIVE_SEED = (
    "DoesEntityExist", "GetClockHours", "GetEntityCoords", "GetEntityHeading", "GetEntitySpeed",
    "HasModelLoaded", "IsModelValid", "PlayerPedId", "RequestModel", "SetEntityHeading", "SetModelAsNoLongerNeeded",
)
NATIVE_SLOT = {"b": "boolean", "e": "VimpEntityHandle", "f": "number", "h": "VimpModelKey|string", "i": "integer", "v": "VimpVector3"}
AUDIO_AND_CODEC_ALIASES = {"CreateAudioSubmix", "FormatStackTrace", "json.encode", "msgpack.pack", "vector3"}

COMMON = """
--- Full-width GTA VI model key; Lua integers preserve all 64 bits as a signed bit pattern.
--- Model names/32-bit JOAAT hashes are not model keys.
---@alias VimpModelKey integer

--- Integer resource handle, not an engine pointer.
---@alias VimpEntityHandle integer

---@class VimpVector3
---@field x number
---@field y number
---@field z number
---@operator add(VimpVector3): VimpVector3
---@operator sub(VimpVector3): VimpVector3
---@operator len: number

---@class VimpPromise
---@field resolve fun(self: VimpPromise, value?: any)
---@field reject fun(self: VimpPromise, reason?: any)
---@field next fun(self: VimpPromise, callback: function)

---@class VimpStateBag
---@field [string] any
---@field set fun(self: VimpStateBag, key: string, value: any, replicate: boolean)

---@class VimpStateOwner
---@field state VimpStateBag

--- Defines exports by calling the table and calls other resources' exports by key.
---@class VimpExports
---@overload fun(name: string, fn: function)
---@field [string] table<string, function>
""".strip()


def read_json(rel: str):
    return json.loads((ROOT / rel).read_text(encoding="utf-8"))


def clean(text: str) -> str:
    return " ".join(text.split())


def identifier(name: str) -> bool:
    return bool(IDENT.fullmatch(name)) and name not in KEYWORDS


def name_parts(name: str) -> list[str]:
    parts = name.split(".")
    if not all(identifier(p) for p in parts):
        raise ValueError(f"invalid Lua declaration name: {name!r}")
    return parts


def annotation(entry: dict) -> str:
    atoms = entry["type"].split("|")
    typ = [TYPE[a] for a in atoms]  # a new metadata type must be reviewed, not guessed
    if entry.get("units") == "64-bit model key":
        typ = ["VimpModelKey" if t == "integer" else t for t in typ]
    return "|".join(typ)


def describe(lines: list[str], text: str):
    if text:
        lines.append(f"--- {clean(text)}")


def declared_function(name: str, item: dict) -> list[str]:
    names = []
    lines: list[str] = []
    describe(lines, item["summary"])
    describe(lines, item.get("notes", ""))
    if name == "CreateVehicle":
        # A vector shifts the plate into the Z slot. FiveM scripts can still pass networking flags instead.
        lines.extend([
            "---@overload fun(model: VimpModelKey|string, pos: VimpVector3, heading?: number, plate?: string): integer",
            "---@overload fun(model: VimpModelKey|string, pos: VimpVector3, heading: number, isNetwork: boolean, netMissionEntity?: boolean): integer",
            "---@overload fun(model: VimpModelKey|string, x: number, y: number, z: number, heading: number, isNetwork: boolean, netMissionEntity?: boolean): integer",
        ])
    for p in item["params"]:
        n = p["name"]
        if n != "..." and not identifier(n):
            n = f"arg{len(names) + 1}"
        if n in names:
            raise ValueError(f"duplicate parameter {n} in {name}")
        names.append(n)
        opt = "?" if p.get("optional") and n != "..." else ""
        lines.append(f"---@param {n}{opt} {annotation(p)} #{clean(p.get('desc', ''))}".rstrip("#"))
    for r in item["returns"]:
        typ = "VimpStateOwner" if name in ("Entity", "Player") else annotation(r)
        lines.append(f"---@return {typ} #{clean(r.get('desc', ''))}".rstrip("#"))
    return lines + [f"function {name}({', '.join(names)}) end", ""]


def exact_aliases() -> set[frozenset[str]]:
    """Recognize direct aliases in the Lua prelude rather than assuming grouped docs are the same ABI."""
    direct = set()
    for rel in ("server/src/prelude.lua", "server/src/prelude_compat.lua"):
        for a, b in re.findall(r"^[ \t]*([\w.]+)[ \t]*=[ \t]*([\w.]+)[ \t]*(?:--[^\n]*)?$", (ROOT / rel).read_text(encoding="utf-8"), re.M):
            direct.add(frozenset((a, b)))
    return direct


def render_natives(claimed: set[str]) -> list[str]:
    db = {r["n"]: r for r in read_json("docs/natives-named.json")["natives"]}
    exposed = {name: (int(native, 16), result, slots)
               for name, native, result, slots in NATIVE.findall((ROOT / "client/natives_fivem.inc").read_text(encoding="utf-8"))}
    lines: list[str] = []
    for name in NATIVE_SEED:
        rec = db[name]
        nid, result, slots = exposed[name]
        if nid != int(rec["id"], 16) or rec["c"] not in ("verified", "corroborated", "vimp"):
            raise ValueError(f"{name}: client/native metadata disagree or confidence changed")
        if name in claimed:
            continue  # documented scripting wrappers take priority over a runtime native
        if name.startswith(("HasModel", "IsModel", "RequestModel", "SetModel")) and not slots.startswith("h"):
            raise ValueError(f"{name}: expected a full-width model slot")
        override = rec.get("ov") or {}
        params = override.get("params", [])[:len(slots)]
        names = []
        describe(lines, override.get("summary", "") or f"Client native from the runtime catalogue ({rec['c']}).")
        for i, slot in enumerate(slots):
            param = params[i] if i < len(params) else {}
            n = param.get("name", "model" if slot == "h" else f"arg{i + 1}")
            if not identifier(n):
                raise ValueError(f"{name}: invalid native parameter {n!r}")
            names.append(n)
            # The runtime marshals an omitted trailing boolean as false, as used by existing resources.
            opt = "?" if all(c == "b" for c in slots[i:]) else ""
            lines.append(f"---@param {n}{opt} {NATIVE_SLOT[slot]}")
        if result != "-":
            lines.append(f"---@return {NATIVE_SLOT[result]}")
        lines.extend([f"function {name}({', '.join(names)}) end", ""])
    return lines


def generate(api: dict) -> dict[str, str]:
    aliases = exact_aliases()
    declare: dict[str, dict[str, list[str]]] = {side: {} for side in SIDE}
    special = {"GlobalState": "VimpStateBag", "LocalPlayer": "VimpStateOwner", "exports": "VimpExports"}
    for item in api["cfx"]:
        side = item["side"]
        name = item["name"]
        if name == "GetEntityModel":
            # CFX docs group the client wrapper; prelude_compat.lua also exposes the
            # server's authoritative model key (script.rs converts it to i64, not i32).
            side = "shared"
        ns = declare[side]
        for n in [name, *item.get("aliases", [])]:
            name_parts(n)
            if n in ns:
                raise ValueError(f"{side}: duplicate declaration of {n}")
            if n in special:
                ns[n] = [f"--- {clean(item['summary'])}", f"---@type {special[n]}", f"{n} = {{}}", ""]
            elif n == name or (name not in AUDIO_AND_CODEC_ALIASES and frozenset((n, name)) in aliases):
                ns[n] = declared_function(n, item)
            else:
                # Some reference groups list distinctly-shaped helpers or compatibility
                # stubs. They get name completion but no invented parameter/return type.
                ns[n] = [f"--- Documented with {name}; this alias has no separate typed signature.",
                         "---@type function", f"{n} = function(...) end", ""]
    for side in ("client", "server"):
        if set(declare[side]) & set(declare["shared"]):
            raise ValueError(f"{side} duplicates shared declarations")
    header = ["---@meta _", "--- Generated by tools/gen_luals_sdk.py. Editor metadata only; never run as a resource.", ""]
    output = {}
    for side in SIDE:
        default_names = {name.split(".")[0] for name in declare[side] if "." in name}
        lines = list(header)
        if side == "shared":
            lines.extend([COMMON, "", "--- Script event source, or nil outside a sourced callback.",
                          "---@type integer|nil", "source = nil", ""])
        # Namespace initializers live only where first needed. The libraries are
        # used together on the client/server; do not erase Citizen's other methods.
        if side != "shared":
            default_names -= {name.split(".")[0] for name in declare["shared"] if "." in name}
        lines.extend(f"{n} = {{}}" for n in sorted(default_names))
        if default_names:
            lines.append("")
        for name in sorted(declare[side]):
            lines.extend(declare[side][name])
        if side == "client":
            lines.extend(["--- Client runtime catalogue seed. Game-native names: ScriptHook VI NativeDB",
                          "--- (CC BY 4.0, https://github.com/modpapi/scripthook-vi), via ViceHook.",
                          "--- Adapted here to VI:MP Lua ABI and editor annotations.", ""])
            lines.extend(render_natives(set(declare[side]) | set(declare["shared"])))
        output[side] = "\n".join(lines).rstrip() + "\n"
    return output


def undocumented(api: dict) -> list[str]:
    missing = set(check_cfx_coverage(api, load_prelude_globals()))
    # These legacy gaps predate the editor SDK. This is a baseline, not a
    # promise about their sides/signatures. Newly exposed globals require docs.
    known = set(read_json("tools/luals_sdk_baseline.json"))
    return sorted(missing - known)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="fail on stale generated files or new undocumented globals")
    args = parser.parse_args()
    api = read_json("tools/vimp_api_docs.json")
    missing = undocumented(api)
    if missing:
        parser.exit(1, f"Document new prelude globals in tools/vimp_api_docs.json: {', '.join(missing)}\n")
    stale = []
    for side, content in generate(api).items():
        path = OUTPUT / side / "vimp.lua"
        data = content.encode("utf-8")
        if args.check:
            if not path.is_file() or path.read_text(encoding="utf-8") != content:
                stale.append(path.relative_to(ROOT).as_posix())
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
    if stale:
        parser.exit(1, f"Regenerate stale LuaLS files (python3 tools/gen_luals_sdk.py): {', '.join(stale)}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
