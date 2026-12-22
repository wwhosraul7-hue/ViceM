"""Passive pilot: attest the exact native window, then map measured Win32 crop."""
import importlib.util
import json
import math
import os
import platform
from pathlib import Path
import subprocess
import time

_spec = importlib.util.spec_from_file_location("nui_frame_geometry", Path(__file__).resolve().with_name("frame_geometry.py"))
_module = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(_module)
content_insets = _module.content_insets

def crossarch_window_owner(bundle, *, architecture=None):
    # The outer Contents/MacOS/wine is a launcher. CoreGraphics windows belong
    # to the nested, native Wine app in the trusted MetalSharp distribution.
    # Do not broaden matching to a filename or infer a different installation.
    arch=architecture or platform.machine()
    if arch not in ("arm64","aarch64"):
        return None
    input_path=Path(bundle)
    if not input_path.is_absolute():
        return None
    root=input_path.resolve()
    relative=Path("Contents/lib/wine/aarch64-unix/wine.app/Contents/MacOS/wine")
    expected=(root/relative).resolve()
    if not expected.is_relative_to(root) or not expected.is_file() or not os.access(expected,os.X_OK):
        return None
    return str(expected)

def resolve(config, geometry, *, run=subprocess.run, clock=time.monotonic, sleep=time.sleep,
            timeout=4, cancel=None, try_later=False, require_birth=False):
    if geometry is None or not config:
        return None
    until=clock()+timeout
    interval=0.12
    def wait():
        nonlocal interval
        remaining=max(0,until-clock())
        if cancel is None:
            sleep(min(interval,remaining))
        else:
            cancel.wait(min(interval,remaining))
        if try_later:
            interval=min(1.0,interval*1.5)
    identity=config["probe"]
    args=[identity,"--probe",str(config["group"]),str(config["birth"]),config["wine"]]
    while clock()<until and (cancel is None or not cancel.is_set()):
        try:
            result=run(args,capture_output=True,check=True,timeout=0.8)
            data=json.loads(result.stdout)
            if not isinstance(data,dict):
                return None
            pid,wid,frame=(data.get("pid"),data.get("windowID"),data.get("frameQuartzPoints"))
            if not(type(pid) is int and pid>1 and type(wid) is int and 0<wid<=2**32-1 and isinstance(frame,list) and len(frame)==4):
                return None
            if require_birth:
                birth=data.get("ownerLaunchTime")
                if type(birth) not in (int,float) or not math.isfinite(birth) or birth<=0:
                    return None
            crop=content_insets(*frame[2:4],geometry)
            if crop is None:
                if not try_later: return None
                wait();continue
            args_out=("--pid",pid,"--window-id",wid,"--content-insets",*crop,"--pin-size",*frame[2:4])
            return (*args_out,"--owner-birth",birth) if require_birth else args_out
        except (OSError, subprocess.SubprocessError, ValueError):
            wait()
    return None

def deferred(config, geometry, control, cancel):
    # This pre-opened socket pair is not part of the Wine/WK resource protocol.
    # The non-frontmost state is expected at startup and does not block NUI READY.
    args=resolve(config,geometry,timeout=90,cancel=cancel,try_later=True,require_birth=True)
    if args is not None and not cancel.is_set():
        control.sendall(json.dumps([str(a) for a in args]).encode("ascii"))
        return True
    return False
