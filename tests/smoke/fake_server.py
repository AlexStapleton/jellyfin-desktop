#!/usr/bin/env python3
"""Minimal stand-in for a Jellyfin server, for the desktop app's smoke tests.

Usage: fake_server.py <port>

Listens on 127.0.0.1 (port 0 picks a free one) and prints "LISTENING <port>"
on stdout once it accepts connections. Every request is logged to stderr as
"REQ <method> <path>".

- GET /System/Info/Public answers the JSON the app's connectivity check needs.
- Any other GET or HEAD answers a small HTML page whose script logs
  "SMOKE-PAGE-LOADED <location.href>" with console.log; the app writes the
  page's console output to its log (SystemComponent::jsLog).
"""

import http.server
import json
import sys

PAGE = b"""<!doctype html>
<html>
<head><meta charset="utf-8"><title>Fake Jellyfin server</title></head>
<body style="background:#101010;color:#fff">
<h1>Fake Jellyfin server</h1>
<script>console.log("SMOKE-PAGE-LOADED " + location.href);</script>
</body>
</html>
"""

SYSTEM_INFO = json.dumps({
    "Id": "0123456789abcdef0123456789abcdef",
    "ServerName": "smoke-test",
    "Version": "10.11.0",
    "ProductName": "Jellyfin Server",
    "LocalAddress": "",
    "StartupWizardCompleted": True,
}).encode()


class Handler(http.server.BaseHTTPRequestHandler):
    def _send(self, body, content_type):
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        sys.stderr.write("REQ %s %s\n" % (self.command, self.path))
        sys.stderr.flush()
        path = self.path.split("?", 1)[0]
        if path.lower() == "/system/info/public":
            self._send(SYSTEM_INFO, "application/json")
        else:
            self._send(PAGE, "text/html; charset=utf-8")

    def log_message(self, *args):
        pass


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: fake_server.py <port>")
    server = http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), Handler)
    print("LISTENING %d" % server.server_address[1], flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
