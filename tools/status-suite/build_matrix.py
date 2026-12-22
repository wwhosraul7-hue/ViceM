#!/usr/bin/env python3
"""Join a pinned inventory with explicit verification definitions and bot stimuli."""
import argparse
import json
from pathlib import Path

STIMULI = {
    "F1": ("turn", "Stationary heading changes, with holding intervals."),
    "F2": ("gait", "Deterministic gait changes. A game client must confirm animation and actual gait transitions."),
    "F3": ("stopturn", "Stops, direction changes and strafe stimulus; confirm distance and presentation from the live client."),
    "F5": ("crouch", "Crouched movement; compare both stance transitions and gait in the live client."),
    "F7": ("jump,runjump", "Standing and running takeoff; verify landing and drift in the game."),
    "F14": ("injured", "Alternating healthy/injured locomotion; a live run is needed to verify animation."),
    "F15": ("teleport", "Marked displacement; also repeat with script/respawn/command paths on a live source."),
    "L5": ("rifle", "Holster, draw and hold; also compare switching between two equipped weapons."),
    "L6": ("rifle", "Holstered rifle on the remote player before and after draw."),
    "C1": ("aim", "Observer watches weapon pose and target direction; fast sweep needs a live source."),
    "C2": ("shoot", "Single repeatable pistol actor and synthetic zero-damage shot events."),
    "C7": ("shoot,melee", "Paired punch-like melee stimulus only; live source for kick/knife/takedown."),
    "C8": ("reload", "Fixed reload stimulus; this does not validate the observer's reload presentation."),
    "V1": ("carride", "Driver door/seat loop only; live passenger seat and late-join checks remain."),
    "V4": ("carride", "Ordinary exit only; a live actor covers exit at speed."),
    "V5": ("car", "Straight, reverse and braking; live source for curved paths, drifts and burnouts."),
    "V10": ("steer", "Parked vehicle stimulus; a live run must also cover owner leaving and late join."),
    "D4": ("lights", "Off, low and high beam phases; verify actual light output in the observer."),
    "D5": ("hazards", "Left, right, and both; visually check flash and exit behavior."),
    "D6": ("ambulance", "Horn epochs; check game audio against the horn-on intervals."),
    "D7": ("ambulance", "Siren lights-only, sound-on and off epochs."),
    "D8": ("engine", "Explicit engine on/off/on while parked; compare sound and state at the observer."),
    "D2": ("doors", "Alternates closed and one open panel at a time. Use a compatible four-door vehicle."),
    "D10": ("vehhealth", "Normalized engine/body changes with return to baseline; smoke and fire not asserted."),
    "D11": ("detach", "Driver door detach stimulus only; dents, bumpers and other panels remain."),
    "D12": ("tyrewindow", "Slot zero tyre and window sequence; verify each on a supported fixture."),
    "D17": ("dirt", "Four repeatable dirt epochs, including a return to clean."),
    "R5": ("turn", "One actor joins after the staging run is armed."),
    "R6": ("turn", "One stationary actor while the observer moves near, far and near again."),
    "R7": ("turn", "One actor disconnects during the timed run; packet-silence coverage is separate."),
}

def build(inventory, checks):
    if checks["source_revision"] != inventory["source"]["revision"]:
        raise ValueError("criteria and inventory revisions differ")
    entries = checks["cases"]
    checks = {entry["id"]: entry["checks"] for entry in entries}
    if len(checks) != len(entries):
        raise ValueError("duplicate criteria ID")
    cases = inventory["cases"]
    input_ids = {row["id"] for row in cases}
    if len(input_ids) != len(cases):
        raise ValueError("duplicate public ID")
    if input_ids != set(checks):
        raise ValueError(f"Mismatched inventory: missing {sorted(input_ids-set(checks))}; extra {sorted(set(checks)-input_ids)}")
    if not set(STIMULI) <= input_ids:
        raise ValueError("bot stimulus references an unknown public ID")
    inventory["source"]["count"] = len(cases)
    for row in cases:
        row["checks"] = checks[row["id"]]
        if not row["checks"]:
            raise ValueError(f"{row['id']}: incomplete verification definition")
        if row["id"] == "C2":
            live = next(c for c in row["checks"] if c["id"] == "live")
            live["state"] = "implemented"
            live["scenario"] = "shoot"
            live["criteria"] = [
                "At the runway use a fixed camera, one sync-shoot actor and a clean baseline.",
                "Capture at least three complete bursts after the actor is visible; compare each emitted shot from the bot log to a visible flash and distinct sound.",
                "Check the shooting animation, flash and audio separately. No missing or doubled cues. Note times in the clip.",
                "If the shot count, a cue, or shared run interval cannot be determined, mark inconclusive.",
            ]
            live["evidence"] = ["video", "client_log", "server_log", "bot_log"]
            row["checks"].append({"id": "observer_presence", "mode": "automated", "state": "implemented",
                                  "scenario": "shoot",
                                  "criteria": "At least three consecutive paired samples of the one connected sync-shoot replica after its start event.",
                                  "evidence": ["markers", "client_log", "server_log"]})
        if row["id"] in ("R5", "R6", "R7"):
            criterion = {
                "R5": "Server records actor joining after arm; nearby client resolves its replica in three paired samples.",
                "R6": "One connected actor: near replica (<=290 m), far replica absent (>=360 m), near replica recreated. Not a boundary-timing test.",
                "R7": "A server-logged drop followed by an independent query of the old ID showing no listed player or replica. Graceful exit only.",
            }[row["id"]]
            row["checks"].append({"id": "scope_witness", "mode": "automated", "state": "implemented",
                                  "scenario": "turn", "criteria": criterion,
                                  "evidence": ["markers", "client_log", "server_log"]})
        if row["id"] in ("D10", "D12"):
            case = row["id"]
            scenario, _ = STIMULI[case]
            criterion = {
                "D10": "Observe stable baseline, independent body and engine health changes, then restoration on one replica vehicle.",
                "D12": "Observe intact, tyre burst, then tyre burst and window broken on slot zero of one replica vehicle.",
            }[case]
            row["checks"].append({"id": "vehicle_native_readback", "mode": "automated", "state": "implemented",
                                  "scenario": scenario, "criteria": criterion,
                                  "evidence": ["markers", "client_log", "server_log"]})
        if row["id"] == "W9":
            row["checks"].append({"id": "native_world_readback", "mode": "automated", "state": "implemented",
                                  "scenario": "server world fixture (no bot required)",
                                  "criteria": "Paired observer and server clock/weather readbacks match both day and night phases.",
                                  "evidence": ["markers", "client_log", "server_log"]})
        if row["id"] in STIMULI:
            scenario, scope = STIMULI[row["id"]]
            row["bot_stimulus"] = {"state": "implemented", "scenario": scenario,
                                   "scope": scope, "category": "partial-or-full-stimulus-only"}
    return inventory

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--inventory", type=Path, required=True)
    ap.add_argument("--checks", type=Path, required=True)
    args = ap.parse_args()
    inventory = json.loads(args.inventory.read_text(encoding="utf-8"))
    checks = json.loads(args.checks.read_text(encoding="utf-8"))
    print(json.dumps(build(inventory, checks), indent=2, ensure_ascii=True))

if __name__ == "__main__":
    main()
