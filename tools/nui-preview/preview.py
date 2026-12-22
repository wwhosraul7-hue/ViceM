#!/usr/bin/env python3
"""Preview trusted local NUI assets with fixture messages, no game or server runtime."""
import argparse
import json
import mimetypes
import re
import sys
from dataclasses import dataclass
from html.parser import HTMLParser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import quote, unquote, urlsplit

PREFIX = "/__vimp_preview/"
TOOLS = Path(__file__).resolve().parent
SCRIPT = f'<script src="{PREFIX}config.js"></script><script src="{PREFIX}bridge.js"></script>'
NAME = re.compile(r"[A-Za-z0-9_-]{1,64}\Z")
CALLBACK = re.compile(r"[A-Za-z0-9_.:-]{1,64}\Z")
STATIC = set(".html .htm .js .mjs .css .json .wasm .txt .png .webp .svg .ico .jpg .jpeg .gif "
             ".woff .woff2 .ttf .otf .mp3 .ogg .wav .mp4 .webm".split())
SPECIAL_MIME = {".wasm": "application/wasm", ".js": "text/javascript", ".mjs": "text/javascript"}
MAX_ASSET = 32 << 20
MAX_PAGE = 2 << 20
MAX_FIXTURE = 256 << 10
CSP = (
    "default-src 'none'; script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; "
    "img-src 'self' data: blob:; media-src 'self' blob:; font-src 'self' data:; "
    "connect-src 'self'; frame-src 'self'; frame-ancestors 'self'; object-src 'none'; "
    "form-action 'none'; base-uri 'none'"
)


class PreviewError(ValueError):
    pass


def limited_file(path, limit):
    with path.open("rb") as file:
        buf = file.read(limit + 1)
    if len(buf) > limit:
        raise PreviewError("File exceeds the preview size limit.")
    return buf


def read_fixture(file):
    if file is None:
        return {"messages": [], "callbacks": {}}

    def bad_constant(_):
        raise PreviewError("Use finite JSON values in the fixture.")

    try:
        data = json.loads(limited_file(file, MAX_FIXTURE), parse_constant=bad_constant)
        # Also reject numeric overflow (1e999 parses as float infinity) and excessive recursion.
        json.dumps(data, allow_nan=False)
    except (ValueError, TypeError, RecursionError, UnicodeError):
        raise PreviewError("Invalid fixture JSON.") from None
    if not isinstance(data, dict) or set(data) - {"messages", "callbacks"}:
        raise PreviewError("Expected a fixture object with messages and callbacks.")
    messages = data.get("messages", [])
    callbacks = data.get("callbacks", {})
    if not isinstance(messages, list) or len(messages) > 128 or any(
        not isinstance(m, dict) or set(m) != {"label", "payload"} or
        not isinstance(m["label"], str) or not 1 <= len(m["label"]) <= 120 for m in messages
    ):
        raise PreviewError("Messages need a label and a payload (maximum 128).")
    if not isinstance(callbacks, dict) or len(callbacks) > 128 or any(not CALLBACK.fullmatch(k) for k in callbacks):
        raise PreviewError("Callbacks must map valid callback names to JSON responses (maximum 128).")
    return {"messages": messages, "callbacks": callbacks}


def static_file(root, raw):
    rel = unquote(raw, errors="strict")
    parts = rel.split("/")
    if any(not p or p.startswith(".") for p in parts) or any(
        ord(c) < 32 or ord(c) == 127 or c in ":\\" for c in rel
    ):
        return None
    candidate = root.joinpath(*parts)
    if candidate.suffix.lower() not in STATIC:
        return None
    path = candidate.resolve()
    if not path.is_relative_to(root) or path.relative_to(root).parts != tuple(parts) or not path.is_file():
        return None  # symlinks and non-canonical paths are intentionally not served.
    return path


class Head(HTMLParser):
    """Find a real HTML tag, not a head-shaped string inside a comment."""
    def __init__(self):
        super().__init__(convert_charrefs=False)
        self.head = None
        self.html = None
        self.doctype = None

    def handle_starttag(self, tag, _attrs):
        if tag == "head" and self.head is None:
            self.head = (*self.getpos(), len(self.get_starttag_text()))
        elif tag == "html" and self.html is None:
            self.html = (*self.getpos(), len(self.get_starttag_text()))

    def handle_decl(self, decl):
        if decl.lower().startswith("doctype") and self.doctype is None:
            self.doctype = (*self.getpos(), len(decl) + 3)


def add_bridge(page):
    html = page.decode("utf-8-sig")
    parser = Head()
    parser.feed(html)
    parser.close()
    placement = parser.head or parser.html or parser.doctype
    if placement:
        line, col, length = placement
        start = sum(len(e) for e in html.splitlines(keepends=True)[:line-1]) + col + length
    else:
        start = 0
    return (html[:start] + SCRIPT + html[start:]).encode("utf-8")


@dataclass(frozen=True)
class Preview:
    root: Path
    page: Path
    config_js: bytes

    @classmethod
    def create(cls, assets, page, resource, fixture):
        root = assets.resolve()
        if not root.is_dir() or not NAME.fullmatch(resource):
            raise PreviewError("Choose an assets directory and a simple resource name.")
        entry = static_file(root, quote(page, safe="/"))
        if not entry or entry.suffix.lower() not in {".html", ".htm"}:
            raise PreviewError("Page must be a local HTML file, relative to the assets directory.")
        add_bridge(limited_file(entry, MAX_PAGE))  # Reject malformed/oversized input before listening.
        if fixture is not None and fixture.resolve().is_relative_to(root):
            raise PreviewError("Keep the fixture outside the served asset directory.")
        cfg = {**read_fixture(fixture), "resource": resource, "page": "/" + quote(page, safe="/")}
        # Parse a quoted JSON string, not an object literal with special __proto__ semantics.
        js = "window.__vimpPreviewConfig=JSON.parse(" + json.dumps(json.dumps(cfg, allow_nan=False)) + ");"
        return cls(root, entry, js.encode())


class PreviewServer(ThreadingHTTPServer):
    daemon_threads = True
    # A local developer tool, not a shared file service.
    request_queue_size = 8

    def __init__(self, preview, port=0):
        self.preview = preview
        super().__init__(("127.0.0.1", port), Handler)


class Handler(BaseHTTPRequestHandler):
    server_version = "VI-MP-preview"
    sys_version = ""

    def setup(self):
        self.timeout = 5
        super().setup()

    def log_message(self, *_args):
        pass  # never log request URLs, values or callback payloads

    def response(self, code, body, mime="text/plain; charset=utf-8"):
        self.send_response(code)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Content-Security-Policy", CSP)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        self.send_header("X-DNS-Prefetch-Control", "off")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Permissions-Policy", "camera=(), microphone=(), geolocation=()")
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def do_GET(self):
        expected = f"127.0.0.1:{self.server.server_port}"
        if self.headers.get_all("Host") != [expected]:
            self.response(403, b"Use the exact loopback URL printed by the preview tool.")
            return
        sites = self.headers.get_all("Sec-Fetch-Site")
        origins = self.headers.get_all("Origin")
        if (sites is not None and sites not in (["same-origin"], ["none"])) or (
            origins is not None and origins != [f"http://{expected}"]
        ):
            self.response(403, b"Open the printed preview URL directly in your browser.")
            return
        try:
            uri = urlsplit(self.path)
            if uri.scheme or uri.netloc:
                self.response(400, b"Only local preview paths are accepted.")
                return
            path = uri.path
            if path in {PREFIX, PREFIX + "panel.js", PREFIX + "config.js", PREFIX + "bridge.js"}:
                if path == PREFIX + "config.js":
                    self.response(200, self.server.preview.config_js, "text/javascript")
                else:
                    name = path[len(PREFIX):] or "panel.html"
                    mime = "text/html; charset=utf-8" if name == "panel.html" else "text/javascript"
                    self.response(200, limited_file(TOOLS / name, MAX_PAGE), mime)
                return
            if not path.startswith("/") or path.startswith(PREFIX):
                self.response(404, b"Not found")
                return
            preview = self.server.preview
            file = static_file(preview.root, path[1:])
            if file is None:
                self.response(404, b"Not found")
                return
            mime = SPECIAL_MIME.get(file.suffix.lower()) or mimetypes.guess_type(file.name)[0] or "application/octet-stream"
            if file == preview.page:
                self.response(200, add_bridge(limited_file(file, MAX_PAGE)), "text/html; charset=utf-8")
            else:
                self.response(200, limited_file(file, MAX_ASSET), mime)
        except (ValueError, OSError, RuntimeError):
            self.response(400, b"Preview asset unavailable.")

    do_HEAD = do_GET


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--assets", required=True, type=Path, help="Trusted directory of UI assets only")
    p.add_argument("--page", default="index.html", help="Entry HTML path relative to --assets")
    p.add_argument("--resource", required=True, help="Mock GetParentResourceName()")
    p.add_argument("--fixture", type=Path, help="Optional JSON messages and callback responses")
    args = p.parse_args(argv)
    try:
        preview = Preview.create(args.assets, args.page, args.resource, args.fixture)
        with PreviewServer(preview) as server:
            print(f"NUI preview: http://127.0.0.1:{server.server_port}{PREFIX}", flush=True)
            server.serve_forever()
    except KeyboardInterrupt:
        return 0
    except (ValueError, OSError, RuntimeError):
        p.exit(2, "Could not use the assets, page or fixture, or open the preview listener.\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
