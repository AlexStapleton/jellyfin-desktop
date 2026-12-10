#!/usr/bin/env python3
"""Cast from the real Desktop app to dev/cast/fake_receiver.py.

Signs in, picks the fake receiver from Web's "Play on" menu, plays a movie,
pauses it, and ends the session, checking each step on the receiver's event
log. Run fake_receiver.py first, on an address this machine can reach and
with --events pointing at the file given here.
"""

import argparse
import contextlib
import getpass
import importlib.util
import json
import os
import pathlib
import subprocess
import tempfile
import time

import websocket

HERE = pathlib.Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("smoke", HERE.parent / "compat" / "smoke-desktop.py")
smoke = importlib.util.module_from_spec(spec)
spec.loader.exec_module(smoke)


class Events:
    def __init__(self, path):
        self.path = pathlib.Path(path)
        self.offset = self.path.stat().st_size if self.path.exists() else 0

    def wait(self, predicate, label, timeout=45):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if self.path.exists():
                with self.path.open() as handle:
                    handle.seek(self.offset)
                    for line in handle:
                        event = json.loads(line)
                        if predicate(event):
                            return event
            time.sleep(0.25)
        raise RuntimeError(f"Receiver did not see {label}")


def click(page, selector, label):
    page.wait(f"Boolean(document.querySelector({json.dumps(selector)})?.offsetParent)", label)
    page.js(f"document.querySelector({json.dumps(selector)}).click()")


def exercise(page, url, username, password, receiver_name, events):
    page.wait('Boolean(document.querySelector("#address") && window.api?.system)', "connection screen")
    page.fill("#address", url)
    page.js('document.querySelector("#connect-form").requestSubmit()')
    page.wait(f'location.href.startsWith({json.dumps(url)}) && document.readyState === "complete"', "server page")
    page.wait('Boolean(document.querySelector("input[type=password]"))', "login form")
    page.js("""
        if (document.querySelector(".manualLoginForm")?.offsetParent === null) {
            document.querySelector(".btnManual")?.click();
        }
    """)
    page.wait("""
        (() => {
            const form = document.querySelector('.manualLoginForm:not(.hide)');
            return Boolean(form?.offsetParent && getEventListeners(form).submit?.length);
        })()
    """, "ready login form")
    page.js(f"""
        const form = document.querySelector('.manualLoginForm:not(.hide)');
        form.querySelector('input[type=text]').value = {json.dumps(username)};
        form.querySelector('input[type=password]').value = {json.dumps(password)};
        form.requestSubmit();
    """)
    page.wait('Boolean(window.ApiClient?.getCurrentUserId()) && !/login/i.test(location.hash + location.pathname)',
              "signed-in Web client")
    page.wait("Boolean(window.api?.cast)", "native cast component")

    # Pick the receiver from the "Play on" menu. Server 12 uses the modern
    # (React) toolbar; older servers use the legacy header and action sheet.
    open_menu = """
        (() => {
            const button = document.querySelector('button[aria-controls="app-remote-play-menu"]')
                ?? document.querySelector('.headerCastButton');
            if (!button?.offsetParent) return false;
            button.click();
            return true;
        })()
    """
    page.wait(open_menu, "cast button")
    choose = f"""
        (() => {{
            const items = Array.from(document.querySelectorAll(
                '#app-remote-play-menu [role=menuitem], .actionSheetMenuItem'));
            const item = items.find(i => i.textContent.includes({json.dumps(receiver_name)}));
            if (!item) return null;
            item.click();
            return item.textContent.trim();
        }})()
    """
    label = page.wait(choose, "receiver in the Play on menu")
    print(f"Play on menu listed and selected: {label}", flush=True)

    events.wait(lambda e: e["event"] == "launch", "LAUNCH")
    identify = events.wait(lambda e: e["event"] == "command" and e["command"] == "Identify", "Identify")
    if identify["missing"]:
        raise RuntimeError(f"Identify lacks {identify['missing']}")
    print(f"Receiver app launched; Identify carried every required field "
          f"(serverAddress {identify['serverAddress']})", flush=True)
    page.wait(f"""
        Array.from(document.querySelectorAll('button[aria-controls="app-remote-play-active-menu"], .headerCastButton'))
            .some(b => b.offsetParent && (b.textContent.includes({json.dumps(receiver_name)})
                                          || b.classList.contains('castButton-active')))
    """, "active cast player in the toolbar")
    print("Toolbar shows the receiver as the active player", flush=True)

    item_id = page.wait("""
        (async () => {
            const client = window.ApiClient;
            const r = await client.getItems(client.getCurrentUserId(), { Recursive: true, IncludeItemTypes: "Movie" });
            return r.Items[0]?.Id;
        })()
    """, "movie id", await_result=True)
    page.js(f'location.hash = "#/details?id=" + {json.dumps(item_id)} + "&serverId=" + window.ApiClient.serverId()')
    click(page, ".mainDetailButtons .btnPlay", "details play button")

    play = events.wait(lambda e: e["event"] == "command" and e["command"] == "PlayNow", "PlayNow")
    if play["missing"] or play["items"] != [item_id]:
        raise RuntimeError(f"PlayNow was malformed: {play}")
    fetch = events.wait(lambda e: e["event"] == "item fetch", "item fetch")
    if fetch.get("status") != 200:
        raise RuntimeError(f"Receiver could not fetch the item with the relayed token: {fetch}")
    print("PlayNow reached the receiver, which fetched the item with the relayed address and token", flush=True)

    page.wait("Boolean(document.querySelector('.nowPlayingBar:not(.hide)')?.offsetParent)", "now playing bar")
    page.wait("/\\d:\\d\\d/.test(document.querySelector('.nowPlayingBar .nowPlayingBarCurrentTime')?.textContent || '')"
              " && !document.querySelector('.nowPlayingBar .nowPlayingBarCurrentTime').textContent.startsWith('0:00 ')",
              "progress from the receiver")
    print("Now playing bar shows the receiver's progress", flush=True)

    click(page, ".nowPlayingBar .playPauseButton", "pause button")
    events.wait(lambda e: e["event"] == "command" and e["command"] in ("PlayPause", "Pause"), "pause command")
    print("Pause button reached the receiver", flush=True)

    # End the session from the active player menu.
    page.wait("""
        (() => {
            const button = document.querySelector('button[aria-controls="app-remote-play-active-menu"]')
                ?? document.querySelector('.headerCastButton');
            if (!button?.offsetParent) return false;
            button.click();
            return true;
        })()
    """, "active cast button")
    page.wait("""
        (() => {
            const item = Array.from(document.querySelectorAll(
                    '#app-remote-play-active-menu [role=menuitem], .btnDisconnect'))
                .filter(i => i.offsetParent).pop();
            if (!item) return false;
            item.click();
            return true;
        })()
    """, "disconnect item")
    page.wait("""
        (() => {
            const yes = Array.from(document.querySelectorAll('.dialog button'))
                .find(b => b.offsetParent && /yes/i.test(b.textContent));
            if (!yes) return false;
            yes.click();
            return true;
        })()
    """, "end session confirmation")
    events.wait(lambda e: e["event"] == "command" and e["command"] == "Stop", "Stop")
    events.wait(lambda e: e["event"] == "stop", "STOP of the receiver app")
    page.wait("""!Array.from(document.querySelectorAll('button[aria-controls="app-remote-play-active-menu"]'))
                  .some(b => b.offsetParent)""", "local player active again")
    print("Ending the session stopped playback and closed the receiver app", flush=True)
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

    events = Events(args.events)
    port = smoke.loopback_port()
    with tempfile.TemporaryDirectory(prefix="jellyfin-desktop-cast-") as scratch:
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
                    exercise(smoke.Page(connection, process), args.url, args.username, password,
                             args.receiver_name, events)
                if process.wait(timeout=20):
                    raise RuntimeError("Desktop exited with an error status")
                print("Clean application exit", flush=True)
            except Exception:
                print("--- application log (cast lines) ---")
                for line in log.read_text(errors="replace").splitlines():
                    if "cast" in line.lower():
                        print(line)
                raise
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.wait(timeout=10)


if __name__ == "__main__":
    main()
