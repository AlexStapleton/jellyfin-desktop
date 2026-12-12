#!/usr/bin/env python3
"""Minimal stand-in for a Jellyfin server, for the desktop app's smoke tests.

Usage: fake_server.py <port>

Listens on 127.0.0.1 (port 0 picks a free one) and prints "LISTENING <port>"
on stdout once it accepts connections. Every request is logged to stderr as
"REQ <method> <path>".

- GET /System/Info/Public answers the JSON the app's connectivity check needs.
- /sso/start redirects to /idp-login on "localhost" (another origin), whose page
  sends the browser back to 127.0.0.1 with window.location, like an SSO login.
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
<script>
console.log("SMOKE-PAGE-LOADED " + location.href);
// Scenario hooks, chosen by the saved server URL's fragment.
if (location.hash === "#sso") {
  setTimeout(() => { window.location = "/sso/start"; }, 500);
}
if (location.hash === "#reset" && !sessionStorage.getItem("smoke-reset")) {
  sessionStorage.setItem("smoke-reset", "1");
  window.initCompleted.then(() => {
    console.log("SMOKE-RESET-CALLED");
    window.api.window.showServerSelection();
  });
}
if (location.hash === "#loadfail") {
  // The server drops the connection for this path, so the load fails.
  setTimeout(() => { window.location = "/loadfail"; }, 500);
}
if (location.hash === "#updates") {
  // Opens Client Settings and reports its Updates section; clicks Check for
  // updates when the build has the update check.
  const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
  window.initCompleted.then(async () => {
    // Jellyfin's button style sets display, which beats the hidden attribute:
    // buttons must be hidden in a way that survives it.
    const css = document.createElement("style");
    css.textContent = ".emby-button { display: inline-flex; }";
    document.head.appendChild(css);
    const shown = (b) => getComputedStyle(b).display !== "none";
    window.NativeShell.openClientSettings();
    const find = () => [...document.querySelectorAll("fieldset")]
      .find((f) => f.querySelector("h2")?.textContent === "Updates");
    let section = null;
    for (let i = 0; i < 100 && !(section = find()); i++) await sleep(100);
    if (!section) {
      console.log("SMOKE-UPDATES-MISSING");
      return;
    }
    const lines = section.querySelectorAll(":scope > div");
    await sleep(500);
    console.log("SMOKE-UPDATES-VERSION " + lines[0].textContent);
    console.log("SMOKE-UPDATES-INITIAL " + lines[1].textContent);
    const dialog = document.getElementById("jmpSettingsDialog");
    console.log("SMOKE-SETTINGS-FOCUS " + (dialog && dialog.contains(document.activeElement) ? "inside" : "outside"));
    const check = [...section.querySelectorAll("button")].find((b) => b.textContent === "Check for updates");
    if (!check || !shown(check)) {
      console.log("SMOKE-UPDATES-NO-CHECK");
    } else {
      check.click();
      for (let i = 0; i < 300; i++) {
        await sleep(100);
        const text = lines[1].textContent;
        if (text && !text.startsWith("Checking")) break;
      }
      const buttons = [...section.querySelectorAll("button")].filter(shown).map((b) => b.textContent);
      console.log("SMOKE-UPDATES-CHECKED " + lines[1].textContent + " | buttons: " + buttons.join(", "));
      if (location.search === "?press-install") {
        [...section.querySelectorAll("button")].find((b) => shown(b) && b.textContent === "Open release page")?.click();
        return;
      }
    }

    // Changing a setting keeps keyboard focus on it (the app echoes every
    // change back; that must not rebuild the section under the focus).
    const box = document.querySelector('[data-setting-key="main.checkForUpdates"]');
    if (box) {
      box.focus();
      box.click();
      await sleep(1000);
      console.log("SMOKE-SETTINGS-KEEPS-FOCUS " + (document.activeElement === box ? "yes" : "no"));
      box.click();
      await sleep(500);
    } else {
      console.log("SMOKE-SETTINGS-KEEPS-FOCUS no-checkbox");
    }
    // Escape closes the dialog.
    document.activeElement.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true }));
    await sleep(300);
    console.log("SMOKE-SETTINGS-ESCAPE " + (document.getElementById("jmpSettingsDialog") ? "still-open" : "closed"));
  });
}
</script>
</body>
</html>
"""

IDP_PAGE = b"""<!doctype html>
<html><body><h1>Fake identity provider</h1>
<script>
console.log("SMOKE-IDP-LOADED " + location.href);
setTimeout(() => { window.location = "http://127.0.0.1:PORT/sso/return?code=1"; }, 500);
</script></body></html>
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
        port = self.server.server_address[1]
        if path == "/sso/start":
            # Like an SSO plugin: redirect to the identity provider, here the same
            # server under another origin (localhost instead of 127.0.0.1).
            self.send_response(302)
            self.send_header("Location", "http://localhost:%d/idp-login" % port)
            self.send_header("Content-Length", "0")
            self.end_headers()
        elif path == "/idp-login":
            # The identity provider sends the user back with a script, which
            # Chromium reports as a clicked link.
            self._send(IDP_PAGE.replace(b"PORT", str(port).encode()), "text/html; charset=utf-8")
        elif path == "/loadfail":
            # Close without an answer: Chromium reports ERR_EMPTY_RESPONSE.
            self.close_connection = True
        elif path.lower() == "/system/info/public":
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
