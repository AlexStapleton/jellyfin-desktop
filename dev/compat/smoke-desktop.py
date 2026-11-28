#!/usr/bin/env python3
"""Exercise Desktop against the two local compatibility fixtures."""

import argparse
import contextlib
import getpass
import json
import pathlib
import socket
import subprocess
import tempfile
import time
import urllib.parse
import urllib.request
import uuid

import websocket


def wait_for(check, label, process, timeout=45):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise RuntimeError(f"Desktop exited ({process.returncode}) before {label}")
        try:
            result = check()
            if result:
                return result
        except (OSError, ValueError, websocket.WebSocketTimeoutException):
            pass
        time.sleep(0.25)
    raise RuntimeError(f"Desktop did not reach {label}")


def loopback_port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def webengine_endpoint(port):
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    with opener.open(f"http://127.0.0.1:{port}/json/list", timeout=2) as response:
        pages = json.load(response)
    return next(
        (page["webSocketDebuggerUrl"] for page in pages
         if page["type"] == "page" and page["url"].startswith("qrc:")),
        None,
    )


class Page:
    def __init__(self, connection, process):
        self.connection = connection
        self.process = process
        self.sequence = 0

    def js(self, expression, await_result=False):
        self.sequence += 1
        self.connection.send(json.dumps({
            "id": self.sequence,
            "method": "Runtime.evaluate",
            "params": {
                "expression": expression,
                "returnByValue": True,
                "awaitPromise": await_result,
            },
        }))
        while True:
            message = json.loads(self.connection.recv())
            if message.get("id") == self.sequence:
                break
        result = message.get("result")
        if not result or "exceptionDetails" in result:
            raise ValueError("Web page evaluation failed")
        return result["result"].get("value")

    def wait(self, expression, label, await_result=False):
        return wait_for(lambda: self.js(expression, await_result), label, self.process)

    def fill(self, selector, value):
        self.js(f"""
            (() => {{
                const input = document.querySelector({json.dumps(selector)});
                const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value").set;
                setter.call(input, {json.dumps(value)});
                input.dispatchEvent(new Event("input", {{ bubbles: true }}));
            }})()
        """)


def authorize_quick_connect(url, username, password, code):
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    identity = (f'MediaBrowser Client="Desktop compatibility lab", Device="Lab authorizer", '
                f'DeviceId="{uuid.uuid4()}", Version="1"')

    def post(path, authorization, body=None):
        request = urllib.request.Request(
            url + path, headers={"Authorization": authorization, "Content-Type": "application/json"},
            data=json.dumps(body).encode() if body is not None else b"", method="POST",
        )
        with opener.open(request, timeout=10) as response:
            data = response.read()
        return json.loads(data) if data else None

    account = post("Users/AuthenticateByName", identity, {"Username": username, "Pw": password})
    authorization = f'{identity}, Token="{account["AccessToken"]}"'
    try:
        if post("QuickConnect/Authorize?" + urllib.parse.urlencode({"code": code}), authorization) is not True:
            raise RuntimeError("Fixture server rejected the Quick Connect authorization")
    finally:
        post("Sessions/Logout", authorization)


def exercise(page, url, username, password, *, close_during_playback, quick_connect, transcode, subtitle):
    page.wait('Boolean(document.querySelector("#address") && window.api?.system)', "connection screen")
    page.fill("#address", url)
    page.js('document.querySelector("#connect-form").requestSubmit()')
    page.wait(
        f'location.href.startsWith({json.dumps(url)}) && document.readyState === "complete"',
        "HTTPS navigation to the fixture",
    )
    if quick_connect:
        page.wait('Boolean(document.querySelector(".btnQuick")?.offsetParent)', "Quick Connect button")
        page.js('document.querySelector(".btnQuick").click()')
        code = page.wait(r"""
            (document.querySelector("#quickConnectAlert")?.textContent ?? document.body.innerText)
                .match(/Enter code\s+(\d{6})\b/i)?.[1]
        """, "Quick Connect code")
        authorize_quick_connect(url, username, password, code)
    else:
        page.wait('Boolean(document.querySelector("input[type=password]"))', "login form")
        page.js("""
            if (document.querySelector(".manualLoginForm")?.offsetParent === null) {
                document.querySelector(".btnManual")?.click();
            }
        """)
        page.wait('Boolean(document.querySelector("input[type=password]")?.offsetParent)', "visible login form")
        page.fill('input[type=text]', username)
        page.fill('input[type=password]', password)
        page.js('document.querySelector("input[type=password]").closest("form").requestSubmit()')
    page.wait(
        'Boolean(window.ApiClient?.getCurrentUserId()) && !/login/i.test(location.hash + location.pathname)',
        "signed-in Web client",
    )
    # Use Web's local playback preferences to make negotiation deterministic.
    bitrate = "400000" if transcode else "50000000"
    page.js(f"""
        for (const local of ["true", "false"]) {{
            localStorage.setItem("enableautobitratebitrate-Video-" + local, "false");
            localStorage.setItem("maxbitrate-Video-" + local, "{bitrate}");
        }}
    """)
    title = "Playback Graphical" if subtitle == "graphical" else "Playback Baseline"
    item_id = page.wait(f"""
        (async () => {{
            const client = window.ApiClient;
            const response = await client.getItems(client.getCurrentUserId(), {{
                Recursive: true,
                IncludeItemTypes: "Movie"
            }});
            return response.Items.find(item => item.Name === {json.dumps(title)})?.Id;
        }})()
    """, "indexed fixture title", await_result=True)
    page.js(f'location.hash = "#/details?id=" + {json.dumps(item_id)} + "&serverId=" + window.ApiClient.serverId()')
    play_button = """
        Array.from(document.querySelectorAll("button.btnPlay,button[title=Play],button[aria-label=Play]"))
            .find(button => button.offsetParent)
    """
    page.wait(f"Boolean({play_button})", "visible play button")
    subtitle_index = None
    if subtitle:
        subtitle_index = page.wait("""
            Array.from(document.querySelectorAll(".selectSubtitles option"))
                .find(option => option.value !== "" && Number(option.value) >= 0)?.value
        """, f"{subtitle} subtitle option")
        page.js(f"""
            const subtitleSelect = document.querySelector(".selectSubtitles");
            subtitleSelect.value = {json.dumps(subtitle_index)};
            subtitleSelect.dispatchEvent(new Event("change", {{ bubbles: true }}));
        """)
    page.js(f"({play_button}).click()")

    position = "new Promise(resolve => window.api.player.getPosition(resolve))"
    first_position = page.wait(f"({position}).then(value => Number(value) > 1000 && Number(value))",
                               "mpv playing past one second", await_result=True)
    page.wait(f"({position}).then(value => Number(value) > {first_position} + 300)",
              "mpv playback position advancing", await_result=True)
    expected = "Transcode" if transcode else "DirectPlay"
    subtitle_check = (f" && session.PlayState?.SubtitleStreamIndex === {int(subtitle_index)}"
                      if subtitle_index is not None else "")
    page.wait(f"""
        (async () => {{
            const client = window.ApiClient;
            const sessions = await client.getSessions({{ deviceId: client.deviceId() }});
            return sessions.some(session =>
                session.NowPlayingItem?.Id === {json.dumps(item_id)} &&
                session.PlayState?.PlayMethod === {json.dumps(expected)}{subtitle_check}
            );
        }})()
    """, f"server session reporting {expected}", await_result=True)
    login = "Quick Connect" if quick_connect else "password sign-in"
    track = f" with {subtitle} subtitle selected" if subtitle else ""
    print(f"{url}: trusted HTTPS, {login}, and mpv {expected}{track} passed", flush=True)

    if not close_during_playback:
        page.js("window.api.player.stop()")
        time.sleep(2)
    try:
        page.js("window.api.system.exit()")
    except websocket.WebSocketConnectionClosedException:
        pass  # The application can close the connection before replying.


def smoke(binary, url, username, password, **options):
    port = loopback_port()
    with tempfile.TemporaryDirectory(prefix="jellyfin-desktop-smoke-") as scratch:
        log = pathlib.Path(scratch) / "app.log"
        config = pathlib.Path(scratch) / "config"
        with log.open("w") as output, subprocess.Popen(
            [str(binary), "--config-dir", str(config), "--windowed", "--log-level", "debug",
             "--remote-debugging-port", f"127.0.0.1:{port}"],
            stdout=output, stderr=subprocess.STDOUT,
        ) as process:
            try:
                endpoint = wait_for(lambda: webengine_endpoint(port), "WebEngine test endpoint", process)
                with contextlib.closing(websocket.create_connection(
                    endpoint, timeout=5, suppress_origin=True, http_no_proxy=["127.0.0.1"]
                )) as connection:
                    exercise(Page(connection, process), url, username, password, **options)
                status = process.wait(timeout=20)
                if status:
                    raise RuntimeError(f"Desktop exited with status {status}")
                print(f"{url}: clean application exit", flush=True)
            finally:
                if process.poll() is None:
                    process.terminate()
                    try:
                        process.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait(timeout=5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=pathlib.Path)
    parser.add_argument("--port", type=int, default=18443)
    parser.add_argument("--username", default="fixture-admin")
    parser.add_argument("--password-file", type=pathlib.Path,
                        help="Private file containing the disposable fixture account password")
    parser.add_argument("--close-during-playback", action="store_true")
    parser.add_argument("--quick-connect", action="store_true",
                        help="Sign in with Quick Connect and authorize it using a second fixture session")
    parser.add_argument("--transcode", action="store_true",
                        help="Use a low playback bitrate and verify the server reports Transcode")
    parser.add_argument("--subtitle", choices=("text", "graphical"),
                        help="Select a subtitle and verify the server reports the selected stream")
    args = parser.parse_args()
    if not args.binary.is_file():
        parser.error(f"Desktop binary does not exist: {args.binary}")
    password = (args.password_file.read_text().rstrip("\r\n") if args.password_file
                else getpass.getpass("Disposable fixture account password: "))
    for fixture in ("jf10", "jf12"):
        smoke(args.binary.resolve(), f"https://localhost:{args.port}/{fixture}/",
              args.username, password, close_during_playback=args.close_during_playback,
              quick_connect=args.quick_connect, transcode=args.transcode, subtitle=args.subtitle)


if __name__ == "__main__":
    main()
