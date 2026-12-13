#!/usr/bin/env python3
"""Switch a playing video from Desktop to dev/cast/fake_receiver.py and use the player screen.

Plays a movie on Desktop, moves it to the fake receiver with the cast button
in the video player screen (which stays open), then uses that screen the way
a person would: pause, the seek bar, rewind and fast forward, the chapter
buttons, the audio and subtitle menus, the settings menu, volume, mute and
the keyboard. Fails on any script error in the page and when a control does
not reach the receiver.

Before 2.4.1 the timeline stayed at 0 with "Ends at Invalid Date", and the
subtitle menu, the settings menu, the chapter buttons and keys, and the
speed keys threw (owner report, 2026-12-12).

Needs a movie with at least two audio tracks, one subtitle track and two
chapters (the first movie the user can see is used). Run fake_receiver.py
first, as for smoke-cast.py. Prints no addresses, tokens or item details.
"""

import argparse
import contextlib
import getpass
import importlib.util
import json
import os
import pathlib
import re
import subprocess
import tempfile
import time

import websocket

HERE = pathlib.Path(__file__).resolve().parent


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


smoke = load("smoke", HERE.parent / "compat" / "smoke-desktop.py")
cast = load("smoke_cast", HERE / "smoke-cast.py")

OSD_STATE = """JSON.stringify({
    hash: location.hash,
    position: document.querySelector('.osdPositionText')?.textContent,
    endsAt: (document.querySelector('.osdEndsAt') || document.querySelector('.endsAtText'))?.textContent?.trim() || '',
})"""

ERROR_LINE = re.compile(r"Uncaught|TypeError|is not a function")

KEYS = {" ": (32, "Space"), "ArrowLeft": (37, "ArrowLeft"), "ArrowRight": (39, "ArrowRight"),
        "m": (77, "KeyM"), ">": (190, "Period"), "<": (188, "Comma"),
        "PageUp": (33, "PageUp"), "PageDown": (34, "PageDown")}


class Screen:
    """The video player screen, driven with real mouse and key input."""

    def __init__(self, page, log):
        self.page = page
        self.log = log
        self.log_offset = log.stat().st_size

    def cdp(self, method, params):
        page = self.page
        page.sequence += 1
        page.connection.send(json.dumps({"id": page.sequence, "method": method, "params": params}))
        while json.loads(page.connection.recv()).get("id") != page.sequence:
            pass

    def show_controls(self):
        for x in (300, 340, 380):
            self.cdp("Input.dispatchMouseEvent", {"type": "mouseMoved", "x": x, "y": 400})
            time.sleep(0.1)

    def key(self, key):
        code, name = KEYS[key]
        params = {"key": key, "code": name, "windowsVirtualKeyCode": code, "nativeVirtualKeyCode": code}
        if key in (">", "<"):
            params["modifiers"] = 8  # Shift
        if len(key) == 1:
            params["text"] = key
        self.cdp("Input.dispatchKeyEvent", {"type": "keyDown", **params})
        self.cdp("Input.dispatchKeyEvent", {"type": "keyUp", **params})

    def click(self, selector):
        self.show_controls()
        result = self.page.js(f"""(() => {{
            const b = document.querySelector({json.dumps(selector)});
            if (!b || b.classList.contains('hide') || !b.offsetParent) return false;
            b.click(); return true; }})()""")
        if not result:
            raise RuntimeError(f"{selector} is not shown in the player screen")

    def pick(self, menu, predicate):
        """Choose the first menu entry whose (text, position) matches."""
        js = f"""(() => {{
            const items = Array.from(document.querySelectorAll('.actionSheetMenuItem')).filter(i => i.offsetParent);
            const item = items.find((x, k) => ({predicate})(x.textContent.trim(), k));
            if (!item) return null;
            item.click(); return item.textContent.trim(); }})()"""
        return self.page.wait(js, f"an entry in the {menu} menu")

    def errors(self):
        found = json.loads(self.page.js("JSON.stringify(window.__osdErrors.splice(0))"))
        with self.log.open(errors="replace") as handle:
            handle.seek(self.log_offset)
            found += [line.strip() for line in handle if ERROR_LINE.search(line)]
            self.log_offset = handle.tell()
        return found

    def step(self, label, action, settle=2.0):
        action()
        time.sleep(settle)
        errors = self.errors()
        if errors:
            raise RuntimeError(f"{label}: script error in the page: {errors[0][:300]}")
        print(f"OK  {label}", flush=True)


def sign_in_and_play(page, url, username, password):
    page.wait('Boolean(document.querySelector("#address") && window.api?.system)', "connection screen")
    page.fill("#address", url)
    page.js('document.querySelector("#connect-form").requestSubmit()')
    page.wait(f'location.href.startsWith({json.dumps(url)}) && document.readyState === "complete"', "server page")
    page.wait('Boolean(document.querySelector("input[type=password]"))', "login form")
    page.js('if (document.querySelector(".manualLoginForm")?.offsetParent === null) '
            'document.querySelector(".btnManual")?.click();')
    page.wait("""(() => { const f = document.querySelector('.manualLoginForm:not(.hide)');
        return Boolean(f?.offsetParent && getEventListeners(f).submit?.length); })()""", "ready login form")
    page.js(f"""const f = document.querySelector('.manualLoginForm:not(.hide)');
        f.querySelector('input[type=text]').value = {json.dumps(username)};
        f.querySelector('input[type=password]').value = {json.dumps(password)};
        f.requestSubmit();""")
    page.wait('Boolean(window.ApiClient?.getCurrentUserId()) && !/login/i.test(location.hash + location.pathname)',
              "signed in")
    page.wait("Boolean(window.api?.cast)", "native cast component")
    item_id = page.wait("""(async () => { const c = window.ApiClient;
        const r = await c.getItems(c.getCurrentUserId(), { Recursive: true, IncludeItemTypes: 'Movie' });
        return r.Items[0]?.Id; })()""", "a movie", await_result=True)
    page.js(f'location.hash = "#/details?id=" + {json.dumps(item_id)} + "&serverId=" + window.ApiClient.serverId()')
    page.wait("Boolean(document.querySelector('.mainDetailButtons .btnPlay')?.offsetParent)", "play button")
    page.js("document.querySelector('.mainDetailButtons .btnPlay').click()")
    page.wait("Boolean(document.querySelector('.videoOsdBottom'))", "video player screen")
    time.sleep(6)


def exercise(page, log, url, username, password, receiver_name, events):
    sign_in_and_play(page, url, username, password)
    screen = Screen(page, log)
    page.js("""(() => { window.__osdErrors = [];
        addEventListener('error', e => __osdErrors.push('error: ' + (e.message || e)));
        addEventListener('unhandledrejection', e => __osdErrors.push('rejection: ' + (e.reason?.message || e.reason)));
    })()""")

    # The cast button in the player screen's header, then the receiver.
    screen.show_controls()
    page.wait("""(() => { const b = Array.from(document.querySelectorAll(
            'button[aria-controls="app-remote-play-menu"], .headerCastButton')).find(x => x.offsetParent);
        if (!b) return false; b.click(); return true; })()""", "cast button in the player screen")
    page.wait(f"""(() => {{ const i = Array.from(document.querySelectorAll(
            '#app-remote-play-menu [role=menuitem], .actionSheetMenuItem'))
        .find(i => i.textContent.includes({json.dumps(receiver_name)})); if (!i) return false; i.click(); return true; }})()""",
              "receiver in the cast menu")
    events.wait(lambda e: e["event"] == "command" and e["command"] == "PlayNow", "PlayNow")
    time.sleep(6)

    def command(name, check=lambda options: True, label=None):
        return events.wait(lambda e: e["event"] == "command" and e["command"] == name and check(e.get("options") or {}),
                           label or name, timeout=15)

    first = json.loads(page.js(OSD_STATE))
    time.sleep(4)
    second = json.loads(page.js(OSD_STATE))
    if first["hash"] != "#/video" or first["position"] == second["position"]:
        raise RuntimeError(f"the timeline does not follow the receiver ({first['position']} then {second['position']})")
    if "Invalid" in second["endsAt"] or not second["endsAt"]:
        raise RuntimeError(f"Ends at is not a time: {second['endsAt']!r}")
    screen.step(f"timeline follows the receiver ({first['position']} -> {second['position']}), {second['endsAt']}",
                lambda: None, 0)

    screen.step("pause button", lambda: screen.click(".videoOsdBottom .btnPause"))
    command("PlayPause")
    screen.step("play button", lambda: screen.click(".videoOsdBottom .btnPause"))
    screen.step("seek bar", lambda: page.js("""(() => { const s = document.querySelector('.osdPositionSlider');
        s.value = 40; s.dispatchEvent(new Event('change', {bubbles: true})); })()"""))
    command("Seek")
    screen.step("rewind", lambda: screen.click(".btnRewind"))
    screen.step("fast forward", lambda: screen.click(".btnFastForward"))
    screen.step("previous chapter button", lambda: screen.click(".btnPreviousChapter"))
    screen.step("next chapter button", lambda: screen.click(".btnNextChapter"))

    screen.step("audio menu", lambda: screen.click(".btnAudio"), 1.5)
    screen.step("second audio track", lambda: screen.pick("audio", "(t, k) => k === 1"))
    command("SetAudioStreamIndex")
    screen.step("subtitle menu", lambda: screen.click(".btnSubtitles"), 1.5)
    screen.step("a subtitle track", lambda: screen.pick("subtitle", "(t, k) => k === 1"))
    command("SetSubtitleStreamIndex", lambda o: o.get("index", -1) >= 0, "a subtitle track")
    screen.step("subtitle menu again", lambda: screen.click(".btnSubtitles"), 1.5)
    screen.step("subtitles off", lambda: screen.pick("subtitle", "(t, k) => k === 0"))
    command("SetSubtitleStreamIndex", lambda o: o.get("index") == -1, "subtitles off")

    screen.step("settings menu", lambda: screen.click(".btnVideoOsdSettings"), 1.5)
    entry = screen.pick("settings", "(t, k) => /repeat/i.test(t)")
    if "undefined" in entry:
        raise RuntimeError(f"settings menu entry reads {entry!r}")
    screen.step(f"settings: {entry}", lambda: None, 1.5)
    screen.step("repeat one", lambda: screen.pick("repeat", "(t, k) => /one/i.test(t)"))
    command("SetRepeatMode")

    screen.step("volume", lambda: page.js("""(() => { const s = document.querySelector('.osdVolumeSlider');
        s.value = 30; s.dispatchEvent(new Event('input', {bubbles: true}));
        s.dispatchEvent(new Event('change', {bubbles: true})); })()"""))
    events.wait(lambda e: e["event"] == "volume", "volume", timeout=15)
    screen.step("mute button", lambda: screen.click(".buttonMute"))
    command("ToggleMute")
    screen.step("unmute button", lambda: screen.click(".buttonMute"))

    for key in (" ", " ", "ArrowLeft", "ArrowRight", "m", "m", ">", "<", "PageUp", "PageDown"):
        screen.step(f"key {key!r}", lambda key=key: screen.key(key))

    page.js("window.api.system.exit()")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("binary")
    parser.add_argument("--url", required=True, help="server URL, ending with /")
    parser.add_argument("--username", required=True)
    parser.add_argument("--password-file")
    parser.add_argument("--events", required=True, help="fake_receiver.py --events file")
    parser.add_argument("--receiver-name", default="Fake Cast TV")
    args = parser.parse_args()
    password = (pathlib.Path(args.password_file).read_text().strip() if args.password_file
                else getpass.getpass("Password: "))

    events = cast.Events(args.events)
    port = smoke.loopback_port()
    with tempfile.TemporaryDirectory(prefix="jellyfin-desktop-cast-osd-") as scratch:
        scratch = pathlib.Path(scratch)
        runtime = scratch / "runtime"
        runtime.mkdir(mode=0o700)
        log = scratch / "app.log"
        with log.open("w") as output, subprocess.Popen(
            [args.binary, "--config-dir", str(scratch / "config"), "--windowed", "--log-level", "debug",
             "--remote-debugging-port", f"127.0.0.1:{port}"],
            stdout=output, stderr=subprocess.STDOUT,
            env={**os.environ, "XDG_RUNTIME_DIR": str(runtime), "XDG_CACHE_HOME": str(scratch / "cache")},
        ) as process:
            try:
                endpoint = smoke.wait_for(lambda: smoke.webengine_endpoint(port), "WebEngine endpoint", process)
                with contextlib.closing(websocket.create_connection(
                        endpoint, timeout=5, suppress_origin=True, http_no_proxy=["127.0.0.1"])) as connection:
                    exercise(smoke.Page(connection, process), log, args.url, args.username, password,
                             args.receiver_name, events)
                if process.wait(timeout=20):
                    raise RuntimeError("Desktop exited with an error status")
                print("Clean application exit", flush=True)
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.wait(timeout=10)


if __name__ == "__main__":
    main()
