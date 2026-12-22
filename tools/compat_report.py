"""Writes docs/FIVEM-NATIVES.md: which of FiveM's functions VI:MP has today, counted from the sources.

It reads names and their registration guards from the sources:
  - FiveM's own natives: ext/native-decls/*.md of a citizenfx/fivem checkout (name, side, game).
  - GTA V's natives as FiveM names them: ext/natives/natives_stash/gta_universal.lua.
  - VI:MP: the Lua preludes, their host tables in script.rs and scripts.cpp, and client/natives_fivem.inc.
  - GTA VI's natives: ViceHook's data/natives-*.json.

    python tools/compat_report.py [fivem checkout] [ViceHook folder]
"""
import collections
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
FIVEM = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else str(ROOT.parent / "cfx-ref" / "fivem"))
VH = pathlib.Path(sys.argv[2] if len(sys.argv) > 2 else str(ROOT.parent / "vicehook"))

# The game natives that FiveM resources call the most (hand-picked from ESX, QBCore, ox and
# pma-voice client code), to see at a glance what a typical resource would find.
COMMON = """
PlayerPedId PlayerId GetEntityCoords SetEntityCoords SetEntityCoordsNoOffset GetEntityHeading SetEntityHeading
GetEntityRotation SetEntityRotation GetEntityVelocity SetEntityVelocity GetEntityModel DoesEntityExist DeleteEntity
FreezeEntityPosition SetEntityVisible SetEntityInvincible SetEntityCollision SetEntityAlpha GetEntityHealth
SetEntityHealth GetEntityMaxHealth IsEntityDead SetEntityAsMissionEntity SetEntityAsNoLongerNeeded
AttachEntityToEntity DetachEntity GetOffsetFromEntityInWorldCoords GetEntityForwardVector IsEntityAVehicle IsEntityAPed
GetHashKey RequestModel HasModelLoaded SetModelAsNoLongerNeeded IsModelInCdimage IsModelValid
CreatePed CreateVehicle CreateObject CreateObjectNoOffset DeletePed DeleteVehicle DeleteObject
SetPlayerModel GetPlayerPed GetPlayerName GetPlayerServerId NetworkIsPlayerActive IsPedAPlayer
IsPedInAnyVehicle GetVehiclePedIsIn GetVehiclePedIsUsing GetPedInVehicleSeat TaskWarpPedIntoVehicle SetPedIntoVehicle
TaskLeaveVehicle TaskEnterVehicle IsPedOnFoot IsPedDeadOrDying IsPedFatallyInjured IsPedRagdoll SetPedToRagdoll
ClearPedTasks ClearPedTasksImmediately TaskPlayAnim StopAnimTask IsEntityPlayingAnim RequestAnimDict HasAnimDictLoaded
RemoveAnimDict TaskStartScenarioInPlace TaskGoToCoordAnyMeans TaskGoStraightToCoord TaskStandStill TaskTurnPedToFaceEntity
SetPedComponentVariation GetPedDrawableVariation SetPedPropIndex ClearPedProp SetPedDefaultComponentVariation
SetPedArmour GetPedArmour SetPedCanRagdoll SetPedMaxHealth ResurrectPed ReviveInjuredPed NetworkResurrectLocalPlayer
GiveWeaponToPed RemoveWeaponFromPed RemoveAllPedWeapons GetSelectedPedWeapon SetCurrentPedWeapon HasPedGotWeapon
SetPedAmmo GetAmmoInPedWeapon IsPedArmed IsPedShooting IsPlayerFreeAiming GetCurrentPedWeapon
SetVehicleNumberPlateText GetVehicleNumberPlateText SetVehicleEngineOn GetIsVehicleEngineRunning SetVehicleDoorsLocked
GetVehicleDoorLockStatus SetVehicleFuelLevel GetVehicleFuelLevel SetVehicleFixed SetVehicleDeformationFixed
SetVehicleEngineHealth GetVehicleEngineHealth GetVehicleBodyHealth SetVehicleBodyHealth SetVehicleColours
SetVehicleCustomPrimaryColour SetVehicleMod GetVehicleMod SetVehicleModKit SetVehicleDirtLevel SetVehicleOnGroundProperly
SetVehicleUndriveable SetVehicleForwardSpeed GetVehicleClass GetDisplayNameFromVehicleModel SetVehicleDoorOpen
SetVehicleDoorShut SetVehicleLights SetVehicleSiren IsVehicleSeatFree GetVehicleMaxNumberOfPassengers GetClosestVehicle
IsControlPressed IsControlJustPressed IsControlJustReleased IsDisabledControlPressed IsDisabledControlJustPressed
DisableControlAction EnableControlAction DisableAllControlActions GetControlNormal GetDisabledControlNormal
DrawMarker DrawRect DrawSprite DrawLine DrawText SetTextFont SetTextScale SetTextColour SetTextEntry AddTextComponentString
BeginTextCommandDisplayText EndTextCommandDisplayText AddTextComponentSubstringPlayerName BeginTextCommandDisplayHelp
EndTextCommandDisplayHelp BeginTextCommandThefeedPost EndTextCommandThefeedPostTicker SetDrawOrigin ClearDrawOrigin
World3dToScreen2d GetScreenCoordFromWorldCoord RequestStreamedTextureDict HasStreamedTextureDictLoaded
AddBlipForCoord AddBlipForEntity AddBlipForRadius RemoveBlip SetBlipSprite SetBlipColour SetBlipScale SetBlipAsShortRange
SetBlipRoute BeginTextCommandSetBlipName EndTextCommandSetBlipName DoesBlipExist SetNewWaypoint
GetGameplayCamCoord GetGameplayCamRot GetGameplayCamFov CreateCam SetCamCoord SetCamRot SetCamActive RenderScriptCams
DestroyCam SetCamFov PointCamAtEntity GetGameplayCamRelativeHeading SetGameplayCamRelativeHeading
DoScreenFadeIn DoScreenFadeOut IsScreenFadedOut IsScreenFadedIn ShutdownLoadingScreen DisplayRadar DisplayHud
HideHudComponentThisFrame SetPauseMenuActive IsPauseMenuActive
GetGameTimer GetFrameTime GetDistanceBetweenCoords GetGroundZFor_3dCoord GetStreetNameAtCoord GetNameOfZone
GetClockHours GetClockMinutes NetworkOverrideClockTime SetClockTime SetWeatherTypeNowPersist SetWeatherTypeNow
SetOverrideWeather ClearOverrideWeather PauseClock
StartShapeTestRay GetShapeTestResult StartExpensiveSynchronousShapeTestLosProbe StartShapeTestLosProbe
PlaySoundFrontend PlaySound StopSound RequestScriptAudioBank
AddExplosion ShootSingleBulletBetweenCoords StartScriptFire StopFireInRange
RequestCollisionAtCoord HasCollisionLoadedAroundEntity SetFocusPosAndVel ClearFocus NewLoadSceneStart
RequestNamedPtfxAsset HasNamedPtfxAssetLoaded UseParticleFxAsset StartParticleFxLoopedOnEntity StopParticleFxLooped
NetworkGetNetworkIdFromEntity NetworkGetEntityFromNetworkId NetworkDoesNetworkIdExist NetworkRequestControlOfEntity
NetworkHasControlOfEntity NetworkGetEntityOwner NetworkIsSessionStarted NetworkSetFriendlyFireOption
SetCanAttackFriendly SetPlayerInvincible SetPlayerControl SetPlayerWantedLevel ClearPlayerWantedLevel
SetMaxWantedLevel GetPlayerWantedLevel SetPoliceIgnorePlayer SetEveryoneIgnorePlayer
SetPedDensityMultiplierThisFrame SetVehicleDensityMultiplierThisFrame SetRandomVehicleDensityMultiplierThisFrame
SetParkedVehicleDensityMultiplierThisFrame SetScenarioPedDensityMultiplierThisFrame ClearAreaOfVehicles ClearAreaOfPeds
SetRelationshipBetweenGroups AddRelationshipGroup SetPedRelationshipGroupHash GetPedBoneIndex GetPedBoneCoords
GetWorldPositionOfEntityBone GetEntityBoneIndexByName DecorSetInt DecorGetInt DecorExistOn DecorRegister
""".split()


def pascal(name):
    return "".join(p[:1].upper() + p[1:].lower() for p in name.split("_") if p)


def cfx_natives():
    """{ FiveM name: (side, game) } from the native-decls markdown headers."""
    out = {}
    for f in sorted((FIVEM / "ext" / "native-decls").glob("*.md")):
        text = f.read_text(encoding="utf-8", errors="replace")
        m = re.match(r"---\n(.*?)\n---", text, re.S)
        # Some declarations comment out "#game: gta5" for compatibility.
        fm = dict(re.findall(r"^[ \t]*(\w+):[ \t]*(\S+)", m.group(1), re.M)) if m else {}
        out[f.stem] = (fm.get("apiset", "client"), fm.get("game", "any"))
    return out


def gta5_natives():
    """{ FiveM name: namespace } of GTA V's named natives."""
    text = (FIVEM / "ext" / "natives" / "natives_stash" / "gta_universal.lua").read_text(encoding="utf-8", errors="replace")
    out = {}
    for m in re.finditer(r'native "([^"]+)"(.*?)(?=\nnative "|\Z)', text, re.S):
        name = m.group(1).lstrip("_")
        if re.match(r"(N_)?0x", name, re.I):
            continue
        ns = re.search(r'ns "([^"]+)"', m.group(2))
        out[pascal(name)] = ns.group(1) if ns else "?"
    return out


def host_names():
    """Functions available to the preludes through the server and client host tables."""
    rust = (ROOT / "server" / "src" / "script.rs").read_text(encoding="utf-8")
    cpp = (ROOT / "client" / "scripts.cpp").read_text(encoding="utf-8")
    server = re.search(r"fn host_table\(.*?Ok\(t\)", rust, re.S)
    client = re.search(r"lua_CFunction\s*>\s*fns\[\]\s*=\s*\{.*?\};", cpp, re.S)
    if not server or not client:
        raise ValueError("Cannot find the Lua host tables in script.rs and scripts.cpp")
    return {
        "server": set(re.findall(r'\bt\.set\(\s*"(\w+)"', server[0])),
        "client": set(re.findall(r'\{\s*"(\w+)"\s*,\s*h_\w+\s*\}', client[0])),
    }


def guard_sides(condition, hosts):
    """Top-level prelude guards can require a side, a host function or both."""
    sides = set(hosts)
    for term in condition.split(" and "):
        if term == "IS_SERVER":
            sides &= {"server"}
        elif term == "not IS_SERVER":
            sides &= {"client"}
        elif m := re.fullmatch(r"host\.(\w+)", term):
            sides = {s for s in sides if m[1] in hosts[s]}
    return sides


def vimp_lua():
    """Collect all sides of each global, including names defined in both preludes."""
    hosts = host_names()
    out = collections.defaultdict(set)
    for filename in ("prelude.lua", "prelude_compat.lua"):
        sides = set(hosts)
        path = ROOT / "server" / "src" / filename
        for line in path.read_text(encoding="utf-8").splitlines():
            # Only the column-zero guards select sides. Nested if/else/end belong to functions.
            line = line.partition("--")[0].rstrip()
            if guard := re.fullmatch(r"if (.+) then", line):
                sides = guard_sides(guard[1], hosts)
            elif line == "else":
                sides = set(hosts) - sides
            elif line == "end":
                sides = set(hosts)
            if not sides:
                continue
            if m := re.match(r"^\s*function\s+([A-Z]\w*)\(", line):
                out[m[1]].update(sides)
            elif m := re.match(r"^\s*([A-Z]\w*(?:,\s*[A-Z]\w*)*)\s*=(?!=)", line):
                for alias in m[1].split(","):
                    out[alias.strip()].update(sides)
    return out


def missing_side(name, side, has):
    """Where a FiveM name is missing. A shared name may already exist on one side."""
    required = ("client", "server") if side == "shared" else (side,)
    absent = [s for s in required if not has(name, s)]
    if len(absent) == 2:
        return "shared"
    return absent[0] if absent else None


def vi_natives():
    """GTA VI's natives from ViceHook: ({ FiveM name } with a checked name, { FiveM name } with a guide name)."""
    src = sorted((VH / "data").glob("natives-*.json"))[-1]
    db = json.loads(src.read_text(encoding="utf-8"))["natives"]
    plain, guide = set(), set()
    for name in db:
        if re.match(r"_?(N_)?0x", name, re.I):
            continue
        (guide if name.startswith("_") else plain).add(pascal(name))
    return plain, guide, len(db)


def main():
    cfx = cfx_natives()
    v5 = gta5_natives()
    lua = vimp_lua()
    inc = set(re.findall(r'^\{"(\w+)"', (ROOT / "client" / "natives_fivem.inc").read_text(encoding="utf-8"), re.M))
    vi_plain, vi_guide, vi_total = vi_natives()

    def has(name, side):
        return side in lua.get(name, ()) or (side == "client" and name in inc)

    o = ["# FiveM compatibility: functions, counted from the code",
         "",
         "Generated by `tools/compat_report.py`. Do not edit by hand: run it again.",
         "The specification is in [FIVEM-COMPAT.md](FIVEM-COMPAT.md).",
         "",
         "## FiveM's own functions (the ones that are not the game's)",
         "",
         "FiveM documents its own functions in `ext/native-decls`. Those for `rdr3` and `ny` are not counted.",
         "Those marked `gta5` depend on GTA V things (timecycles, handling, doors...).",
         "",
         "A name counts when it is exposed on the required side, even if the function is a stub.",
         "A shared name needs both sides to count. The lists below show where each name is still missing.",
         "",
         "| Side | Game | In FiveM | In VI:MP | Missing |",
         "|---|---|---|---|---|"]
    groups = collections.defaultdict(list)
    for name, (side, game) in cfx.items():
        if game in ("rdr3", "ny"):
            continue
        groups[(side, game)].append(name)
    missing = collections.defaultdict(list)
    gta5_missing = 0
    for (side, game), names in sorted(groups.items()):
        count = 0
        for name in names:
            where = missing_side(name, side, has)
            if where is not None:
                count += 1
                if game == "any":
                    missing[where].append(name)
                elif game == "gta5":
                    gta5_missing += 1
        label = {"server": "server", "client": "client", "shared": "both"}[side]
        o.append(f"| {label} | {game} | {len(names)} | {len(names) - count} | {count} |")
    for side, title in (("shared", "on both sides"), ("server", "on the server"), ("client", "on the client")):
        o += ["", f"### Missing {title}", "", ", ".join(f"`{n}`" for n in sorted(missing[side])) or "None."]
    o += ["", f"The missing `gta5` ones are not listed: there are {gta5_missing}"
          + " and nearly all need research into the game (see the natives section of the specification)."]

    o += ["", "## Game natives: GTA V (what resources expect) against GTA VI",
          "",
          f"GTA VI has {vi_total} known natives. {len(vi_plain)} have a reviewed name and {len(vi_guide)} have an unreviewed guide name.",
          f"FiveM names {len(v5)} GTA V natives. The table counts how many exist in GTA VI **under the same name**.",
          "The same name does not guarantee the same arguments.",
          "",
          "| GTA V group | Named in FiveM | Same name in VI | % |",
          "|---|---|---|---|"]
    tot, hit = collections.Counter(), collections.Counter()
    for name, ns in v5.items():
        tot[ns] += 1
        if name in vi_plain or name in vi_guide:
            hit[ns] += 1
    for ns in sorted(tot, key=lambda n: -tot[n]):
        o.append(f"| {ns} | {tot[ns]} | {hit[ns]} | {100 * hit[ns] // tot[ns]} |")
    o.append(f"| **Total** | {sum(tot.values())} | {sum(hit.values())} | {100 * sum(hit.values()) // sum(tot.values())} |")

    o += ["", "## The game natives resources use most",
          "",
          f"Client-side availability of {len(COMMON)} natives picked by hand from ESX, QBCore, ox and pma-voice.",
          "",
          "| Status | Count |", "|---|---|"]
    st = {}
    for n in COMMON:
        if "client" in lua.get(n, ()):
            st[n] = "provided by VI:MP (Lua)"
        elif n in inc:
            st[n] = "VI native, same name"
        elif n in vi_guide:
            st[n] = "VI native with a guide name (not exposed today)"
        else:
            st[n] = "not exposed on the client under that name"
    for k, c in collections.Counter(st.values()).most_common():
        o.append(f"| {k} | {c} |")
    for k in ("not exposed on the client under that name", "VI native with a guide name (not exposed today)"):
        o += ["", f"### {k[0].upper() + k[1:]}", "", ", ".join(f"`{n}`" for n in COMMON if st[n] == k) or "None."]
    (ROOT / "docs" / "FIVEM-NATIVES.md").write_bytes(("\n".join(o) + "\n").encode("utf-8"))
    print("docs/FIVEM-NATIVES.md written")


if __name__ == "__main__":
    main()
