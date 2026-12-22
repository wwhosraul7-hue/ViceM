"""Source-only checks. Run python tools/test_compat_report.py without external checkouts."""
import pathlib
import tempfile
import unittest
from unittest.mock import patch

import compat_report


class CompatibilityTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lua = compat_report.vimp_lua()

    def test_commented_game_filter(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(compat_report, "FIVEM", pathlib.Path(tmp)):
            decls = pathlib.Path(tmp) / "ext" / "native-decls"
            decls.mkdir(parents=True)
            for name, prefix in (("AnyGame", "#"), ("GtaOnly", "")):
                header = f"---\napiset: client\n{prefix}game: gta5\n---\n"
                (decls / f"{name}.md").write_text(header, encoding="utf-8")
            self.assertEqual(compat_report.cfx_natives(), {"AnyGame": ("client", "any"), "GtaOnly": ("client", "gta5")})

    def test_definitions_on_both_sides(self):
        # GetPlayerName appears twice in one file. The other two span both preludes.
        for name in ("GetPlayerName", "GetVehiclePedIsIn", "GetEntityModel"):
            with self.subTest(name=name):
                self.assertEqual(self.lua[name], {"client", "server"})

    def test_else_branch_and_shared_globals(self):
        self.assertEqual(self.lua["TriggerLatentClientEvent"], {"server"})
        self.assertEqual(self.lua["TriggerLatentServerEvent"], {"client"})
        self.assertEqual(self.lua["RegisterCommand"], {"client", "server"})

    def test_multiple_assignment(self):
        self.assertEqual(self.lua["SetResourceKvpNoSync"], {"client", "server"})
        self.assertEqual(self.lua["SetResourceKvpIntNoSync"], {"server"})
        self.assertEqual(self.lua["SetResourceKvpFloatNoSync"], {"server"})

    def test_host_guards(self):
        self.assertEqual(self.lua["CancelEvent"], {"client", "server"})
        for name in ("GetResourceMetadata", "GetRegisteredCommands", "GetStateBagKeys", "IsAceAllowed"):
            with self.subTest(name=name):
                self.assertEqual(self.lua[name], {"server"})

    def test_compound_guard(self):
        hosts = {"client": {"read"}, "server": {"read", "write"}}
        self.assertEqual(compat_report.guard_sides("not IS_SERVER and host.read", hosts), {"client"})
        self.assertEqual(compat_report.guard_sides("not IS_SERVER and host.write", hosts), set())

    def test_missing_side_of_shared_name(self):
        def has(name, side):
            return name == side or name == "both"

        for name, missing in (("both", None), ("client", "server"), ("server", "client"), ("none", "shared")):
            with self.subTest(name=name):
                self.assertEqual(compat_report.missing_side(name, "shared", has), missing)
        self.assertIsNone(compat_report.missing_side("server", "server", has))


if __name__ == "__main__":
    unittest.main()
