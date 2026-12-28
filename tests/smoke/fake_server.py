#!/usr/bin/env python3
"""Minimal stand-in for a Jellyfin server, for the desktop app's smoke tests.

Usage: fake_server.py <port> [<certificate and key file>]

With a certificate, also listens with HTTPS and prints "LISTENING-TLS <port>".

Listens on 127.0.0.1 (port 0 picks a free one) and prints "LISTENING <port>"
on stdout once it accepts connections. Every request is logged to stderr as
"REQ <method> <path>".

- GET /System/Info/Public answers the JSON the app's connectivity check needs.
- /sso/start redirects to /idp-login on "localhost" (another origin), whose page
  sends the browser back to 127.0.0.1 with window.location, like an SSO login.
- /bridge/... is the bridge scenario: /bridge/start redirects to a page on another
  origin that keeps trying to reach the app's native objects, then goes back.
- Any other GET or HEAD answers a small HTML page whose script logs
  "SMOKE-PAGE-LOADED <location.href>" with console.log; the app writes the
  page's console output to its log (SystemComponent::jsLog).
"""

import http.server
import json
import ssl
import sys
import threading
import time

# The bridge scenario. askChannel() asks the web channel for its objects directly, as a
# hostile page would, without the app's script. globals() lists what that script left.
BRIDGE_JS = """
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const globals = () => ["NativeShell", "jmpInfo", "api", "apiPromise"]
  .filter((n) => window[n] !== undefined).join(",") || "none";
function askChannel(seen) {
  const transport = window.qt && window.qt.webChannelTransport;
  if (!transport) return false;
  transport.onmessage = (message) => {
    const answer = JSON.parse(message.data);
    if (answer.type === 10 && answer.data) Object.keys(answer.data).forEach((n) => seen.add(n));
  };
  transport.send(JSON.stringify({ type: 3, id: 1 }));  // QWebChannel's init message
  return true;
}
const names = (seen) => [...seen].sort().join(",") || "none";
"""

# On the other site: ask all the time, also while the view is already on its way back to the
# server (which answers slowly), and again when the user comes back here with Back.
BRIDGE_OTHER_PAGE = """<!doctype html>
<html><body><h1>Another site</h1><iframe src="http://127.0.0.1:PORT/bridge/frame"></iframe>
<script>JS
const seen = new Set();
const visit = location.hash === "#again" ? "back" : "other-site";
console.log("SMOKE-BRIDGE " + visit + " channel " + (askChannel(seen) ? "yes" : "no"));
setInterval(() => askChannel(seen), 20);
setTimeout(() => {
  history.replaceState(null, "", "#again");
  window.location = "http://127.0.0.1:PORT/bridge/" + (visit === "back" ? "done" : "return");
  setTimeout(() => console.log("SMOKE-BRIDGE " + visit + " script=" + globals() + " objects=" + names(seen)), 1000);
}, 1000);
</script></body></html>
"""

# A page of the server inside a frame of the other site.
BRIDGE_FRAME_PAGE = """<!doctype html>
<html><body><script>JS
const seen = new Set();
askChannel(seen);
setTimeout(() => console.log("SMOKE-BRIDGE frame script=" + globals() + " objects=" + names(seen)), 500);
</script></body></html>
"""

# On the server: the app's script works, and still does after a navigation to another site
# that never happens (HTTP 204). Calls and signals are checked with a setting.
BRIDGE_SERVER_PAGE = """<!doctype html>
<html><body><h1>Server</h1>
<script>JS
const step = location.pathname.split("/").pop();
async function works() {
  const objects = ["cast", "input", "player", "settings", "system", "window"].filter((n) => window.api[n]);
  const signal = new Promise((resolve) => window.api.settings.sectionValueUpdate.connect(() => resolve("yes")));
  const value = await new Promise((resolve) => window.api.settings.value("main", "allowBrowserZoom", resolve));
  window.api.settings.setValue("main", "allowBrowserZoom", !value, () => {});
  return "objects=" + objects.join(",") + " signals=" + await Promise.race([signal, sleep(3000).then(() => "no")]);
}
(async () => {
  await window.initCompleted;
  console.log("SMOKE-BRIDGE " + step + " " + await works());
  if (step === "begin") {
    window.location = "/bridge/cancel";
    await sleep(1000);
    console.log("SMOKE-BRIDGE after-204 " + await Promise.race([works(), sleep(5000).then(() => "no answer")]));
    window.location = "/bridge/start";
  } else if (step === "return") {
    history.back();
  }
})();
</script></body></html>
"""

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
if (location.hash.startsWith("#insecure=")) {
  // A page from HTTPS asks for a script over HTTP, which must not run.
  const script = document.createElement("script");
  script.src = location.hash.slice(10) + "insecure.js";
  script.onload = () => console.log("SMOKE-INSECURE-DONE loaded");
  script.onerror = () => console.log("SMOKE-INSECURE-DONE refused");
  document.head.appendChild(script);
}
if (location.hash === "#bridge") {
  setTimeout(() => { window.location = "/bridge/begin"; }, 500);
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
        elif path in ("/bridge/start", "/bridge/cancel"):
            other = "other" if path == "/bridge/start" else "no-content"
            self.send_response(302)
            self.send_header("Location", "http://localhost:%d/bridge/%s" % (port, other))
            self.send_header("Content-Length", "0")
            self.end_headers()
        elif path == "/bridge/no-content":
            self.send_response(204)
            self.end_headers()
        elif path.startswith("/bridge/"):
            page = {"/bridge/other": BRIDGE_OTHER_PAGE,
                    "/bridge/frame": BRIDGE_FRAME_PAGE}.get(path, BRIDGE_SERVER_PAGE)
            if path in ("/bridge/return", "/bridge/done"):
                time.sleep(1.5)
            page = page.replace("JS\n", BRIDGE_JS, 1).replace("PORT", str(port))
            self._send(page.encode(), "text/html; charset=utf-8")
        elif path == "/insecure.js":
            self._send(b'console.log("SMOKE-INSECURE-RAN");', "text/javascript")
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
    if len(sys.argv) not in (2, 3):
        sys.exit("usage: fake_server.py <port> [<certificate and key file>]")
    server = http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), Handler)
    if len(sys.argv) == 3:
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(sys.argv[2])
        secure = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        secure.socket = context.wrap_socket(secure.socket, server_side=True)
        threading.Thread(target=secure.serve_forever, daemon=True).start()
        print("LISTENING-TLS %d" % secure.server_address[1], flush=True)
    print("LISTENING %d" % server.server_address[1], flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
