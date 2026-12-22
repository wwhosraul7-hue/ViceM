import http.client
import json
from pathlib import Path
import tempfile
import threading
import unittest

from preview import Preview, PreviewError, PreviewServer, add_bridge, read_fixture


class PreviewTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.assets = root / "html"
        self.assets.mkdir()
        self.root = root
        self.page = self.assets / "index.html"
        self.page.write_text("<!doctype html><!-- <head> decoy --><html><head><script>window.start=1</script></head></html>")
        (self.assets / "app.css").write_text("body{color:red}")
        (self.assets / "private.lua").write_text("PRIVATE SCRIPT")
        (self.assets / ".env.json").write_text("{}")
        (self.root / "outside.css").write_text("/* private */")
        self.fixture = root / "fixture.json"
        self.fixture.write_text(json.dumps({
            "messages": [{"label": "Show", "payload": {"status": True}}],
            "callbacks": {"close": {"ok": True}, "__proto__": [1]},
        }))
        app = Preview.create(self.assets, "index.html", "my-resource", self.fixture)
        self.server = PreviewServer(app)
        thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(thread.join, 3)
        self.addCleanup(self.server.shutdown)

    def ask(self, path, method="GET", headers=None):
        c = http.client.HTTPConnection("127.0.0.1", self.server.server_port, timeout=3)
        try:
            c.request(method, path, headers=headers or {})
            r = c.getresponse()
            return r.status, r.read(), r.headers
        finally:
            c.close()

    def test_serves_entry_with_early_mock_and_local_assets(self):
        status, body, headers = self.ask("/index.html")
        self.assertEqual(status, 200)
        self.assertLess(body.index(b"/bridge.js"), body.index(b"window.start"))
        self.assertGreater(body.index(b"/bridge.js"), body.index(b"decoy --><html><head>"))
        self.assertIn("connect-src 'self'", headers["Content-Security-Policy"])
        self.assertIn("frame-ancestors 'self'", headers["Content-Security-Policy"])
        self.assertEqual(headers["Cache-Control"], "no-store")
        self.assertEqual(headers["Cross-Origin-Resource-Policy"], "same-origin")
        self.assertEqual(self.ask("/app.css")[:2], (200, b"body{color:red}"))
        self.assertEqual(self.ask("/app.css", method="HEAD")[:2], (200, b""))
        self.assertEqual(self.ask("/__vimp_preview/")[0], 200)
        self.assertIn(b'my-resource', self.ask("/__vimp_preview/config.js")[1])
        self.assertIn(b'window.GetParentResourceName', self.ask("/__vimp_preview/bridge.js")[1])

    def test_refuses_non_preview_paths_and_never_exposes_fixture_file(self):
        for url in ("/../outside.css", "/%2e%2e/outside.css", "/%2e%2e%2foutside.css",
                    "/%5c../outside.css", "/.env.json", "/private.lua", "/fixture.json"):
            self.assertEqual(self.ask(url)[0], 404, url)
        self.assertEqual(self.ask("/app.css", headers={"Host": "not-loopback.example"})[0], 403)
        self.assertEqual(self.ask("/app.css", method="POST")[0], 501)
        for site in ("cross-site", "same-site"):
            self.assertEqual(self.ask("/__vimp_preview/config.js", headers={"Sec-Fetch-Site": site})[0], 403)
        self.assertEqual(self.ask("/__vimp_preview/config.js", headers={"Origin": "https://example.invalid"})[0], 403)
        self.assertEqual(self.ask("/__vimp_preview/config.js", headers={"Sec-Fetch-Site": "same-origin"})[0], 200)
        try:
            (self.assets / "link.css").symlink_to(self.root / "outside.css")
        except OSError:
            return  # Windows requires an OS permission to create this test symlink.
        self.assertEqual(self.ask("/link.css")[0], 404)

    def test_checks_fixture_shape_and_sizes(self):
        self.assertEqual(read_fixture(self.fixture)["callbacks"]["close"], {"ok": True})
        for bad in ('[]', '{"messages":[{}]}', '{"callbacks":{"wrong/name":5}}',
                    '{"callbacks":{"bad":NaN}}', '{"callbacks":{"bad":1e999}}'):
            self.fixture.write_text(bad)
            with self.assertRaises(PreviewError):
                read_fixture(self.fixture)
        with self.assertRaises(PreviewError):
            Preview.create(self.assets, "../outside.css", "my-resource", None)
        exposed = self.assets / "fixture.json"
        exposed.write_text("{}")
        with self.assertRaises(PreviewError):
            Preview.create(self.assets, "index.html", "my-resource", exposed)

    def test_injection_preserves_document_placement(self):
        self.assertTrue(add_bridge(b"<!doctype html><p>plain</p>").startswith(b"<!doctype html><script"))
        self.assertTrue(add_bridge(b"<p>fragment</p>").startswith(b"<script"))
        self.assertIn(b"/bridge.js", add_bridge(b"<html>\n<head lang='en'>\n</head>"))


if __name__ == "__main__":
    unittest.main()
