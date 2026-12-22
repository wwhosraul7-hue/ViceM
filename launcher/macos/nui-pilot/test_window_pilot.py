import json
import subprocess
import tempfile
from pathlib import Path
import unittest
from window_pilot import resolve, crossarch_window_owner
class PilotSelectionTests(unittest.TestCase):
    def test_crossarch_bundle_resolves_nested_owner_not_launcher(self):
        with tempfile.TemporaryDirectory() as td:
            bundle=Path(td)/"Wine.app"
            bundle.mkdir()
            top=bundle/"Contents/MacOS/wine"
            top.parent.mkdir(parents=True)
            top.touch();top.chmod(0o700)
            self.assertIsNone(crossarch_window_owner(bundle,architecture="arm64"))
            inner=bundle/"Contents/lib/wine/aarch64-unix/wine.app/Contents/MacOS/wine"
            inner.parent.mkdir(parents=True)
            inner.touch();inner.chmod(0o700)
            self.assertEqual(crossarch_window_owner(bundle,architecture="arm64"),str(inner.resolve()))
            self.assertIsNone(crossarch_window_owner(bundle,architecture="x86_64"))
            outside=Path(td)/"outside"
            outside.touch();outside.chmod(0o700)
            inner.unlink();inner.symlink_to(outside)
            self.assertIsNone(crossarch_window_owner(bundle,architecture="arm64"))
    def test_emits_exact_owner_and_measured_bounds(self):
        calls=[]
        def run(args,**kwargs):
            calls.append(args)
            return subprocess.CompletedProcess(args,0,json.dumps({"pid":21,"windowID":10,"frameQuartzPoints":[42,35,800,450]}).encode())
        args=resolve({"probe":"/trusted/Identity","wine":"/trusted/Wine","group":20,"birth":100},
                     (1600,900,4,48,4,4),run=run)
        self.assertEqual(calls,[["/trusted/Identity","--probe","20","100","/trusted/Wine"]])
        self.assertEqual(args,("--pid",21,"--window-id",10,"--content-insets",24.0,2.0,2.0,2.0,"--pin-size",800,450))
    def test_fails_closed_without_consistent_geometry(self):
        def run(args,**kwargs):
            return subprocess.CompletedProcess(args,0,json.dumps({"pid":21,"windowID":10,"frameQuartzPoints":[0,0,900,450]}).encode())
        cfg={"probe":"/trusted/Identity","wine":"/trusted/Wine","group":20,"birth":100}
        self.assertIsNone(resolve(cfg,(1600,900,4,48,4,4),run=run))
        self.assertIsNone(resolve(cfg,None,run=lambda *a,**k:self.fail("unmeasured probe")))
    def test_deferred_recovers_only_after_matching_native_window_reappears(self):
        data={"pid":21,"windowID":10,"frameQuartzPoints":[0,0,800,450],"ownerLaunchTime":123.45}
        cfg={"probe":"/trusted/Identity","wine":"/trusted/Wine","group":20,"birth":100}
        count=0; now=0
        def pause(seconds):
            nonlocal now
            now+=seconds
        def run(args,**kwargs):
            nonlocal count
            count+=1
            if now<4.1:
                raise subprocess.CalledProcessError(3,args)
            frame=data if count>9 else {**data,"frameQuartzPoints":[0,0,900,450]}
            return subprocess.CompletedProcess(args,0,json.dumps(frame).encode())
        args=resolve(cfg,(1600,900,4,48,4,4),run=run,clock=lambda:now,sleep=pause,
                     timeout=15,try_later=True,require_birth=True)
        self.assertGreater(now,4)
        self.assertEqual(args,("--pid",21,"--window-id",10,"--content-insets",24.0,2.0,2.0,2.0,"--pin-size",800,450,"--owner-birth",123.45))
    def test_deferred_rejects_missing_birth_and_cancels(self):
        cfg={"probe":"/trusted/Identity","wine":"/trusted/Wine","group":20,"birth":100}
        def run(args,**kwargs):
            data={"pid":21,"windowID":10,"frameQuartzPoints":[0,0,800,450]}
            return subprocess.CompletedProcess(args,0,json.dumps(data).encode())
        self.assertIsNone(resolve(cfg,(1600,900,4,48,4,4),run=run,require_birth=True))
        class Cancel:
            def is_set(self): return True
        self.assertIsNone(resolve(cfg,(1600,900,4,48,4,4),cancel=Cancel(),
                                  run=lambda *args,**kwargs:self.fail("probe called after cancellation")))
if __name__=="__main__": unittest.main()
