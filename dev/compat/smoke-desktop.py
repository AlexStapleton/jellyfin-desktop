#!/usr/bin/env python3
"""Exercise Desktop against the two local compatibility fixtures."""

import argparse
import contextlib
import getpass
import json
import os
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
                "includeCommandLineAPI": True,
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


@contextlib.contextmanager
def fixture_session(url, username, password):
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
        yield lambda path: post(path, authorization)
    finally:
        post("Sessions/Logout", authorization)


def authorize_quick_connect(url, username, password, code):
    with fixture_session(url, username, password) as post:
        if post("QuickConnect/Authorize?" + urllib.parse.urlencode({"code": code})) is not True:
            raise RuntimeError("Fixture server rejected the Quick Connect authorization")


def verify_remote_control(page, url, username, password, session_id, position, item_id):
    route = f"Sessions/{urllib.parse.quote(session_id, safe='')}/Playing/"
    target_session = f"""
        (async () => {{
            const client = window.ApiClient;
            const sessions = await client.getSessions({{ deviceId: client.deviceId() }});
            return sessions.find(session => session.Id === {json.dumps(session_id)});
        }})()
    """
    with fixture_session(url, username, password) as post:
        post(route + "Pause")
        page.wait(f"({target_session}).then(session => session?.PlayState?.IsPaused === true)",
                  "remote pause reported", await_result=True)
        paused_position = page.js(position, await_result=True)
        time.sleep(1)
        if abs(page.js(position, await_result=True) - paused_position) > 250:
            raise RuntimeError("mpv kept advancing after remote pause")
        post(route + "Unpause")
        page.wait(f"({position}).then(value => Number(value) > {paused_position} + 400)",
                  "remote resume advanced playback", await_result=True)
        post(route + "Seek?seekPositionTicks=300000000")
        page.wait(f"({position}).then(value => Number(value) >= 29500 && Number(value) < 40000)",
                  "remote seek reached 30 seconds", await_result=True)
        post(route + "Stop")
        page.wait(f"({target_session}).then(session => Boolean(session) && !session.NowPlayingItem)",
                  "remote stop cleared the server session", await_result=True)
        page.wait(f"""
            (async () => {{
                const client = window.ApiClient;
                const item = await client.getItem(client.getCurrentUserId(), {json.dumps(item_id)});
                return (item.UserData?.PlaybackPositionTicks ?? 0) >= 295000000;
            }})()
        """, "server saved a resume position after remote stop", await_result=True)
    print(f"{url}: remote pause, resume, seek, stop, and saved position passed", flush=True)


def exercise(page, url, username, password, *, close_during_playback, quick_connect, transcode, remux, subtitle,
             remote_control, cancel_first, bridge, alternate_audio):
    page.wait('Boolean(document.querySelector("#address") && window.api?.system)', "connection screen")
    if cancel_first:
        page.fill("#address", f"http://127.0.0.1:{loopback_port()}/")
        page.js('document.querySelector("#connect-form").requestSubmit()')
        page.wait('Boolean(document.querySelector("#connect-button.cancel"))', "cancel button")
        page.js('document.querySelector("#connect-button.cancel").click()')
        page.wait('document.querySelector("#address")?.disabled === false', "connection form restored")
        print(f"{url}: cancel restored the connection form", flush=True)
    page.fill("#address", url)
    page.js('document.querySelector("#connect-form").requestSubmit()')
    page.wait(
        f'location.href.startsWith({json.dumps(url)}) && document.readyState === "complete"',
        "HTTPS navigation to the fixture",
    )
    if quick_connect:
        quick_button = 'Array.from(document.querySelectorAll(".btnQuick")).find(button => button.offsetParent)'
        page.wait(f"(() => {{ const button = {quick_button}; return Boolean(button && getEventListeners(button).click?.length); }})()",
                  "Quick Connect button")
        page.js(f"({quick_button}).click()")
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
        login_selector = '.manualLoginForm:not(.hide)'
        page.wait(f"""
            (() => {{
                const form = document.querySelector({json.dumps(login_selector)});
                return Boolean(form?.offsetParent && getEventListeners(form).submit?.length);
            }})()
        """, "ready login form")
        page.js(f"""
            const form = document.querySelector({json.dumps(login_selector)});
            form.querySelector('input[type=text]').value = {json.dumps(username)};
            form.querySelector('input[type=password]').value = {json.dumps(password)};
            form.requestSubmit();
        """)
    page.wait(
        'Boolean(window.ApiClient?.getCurrentUserId()) && !/login/i.test(location.hash + location.pathname)',
        "signed-in Web client",
    )
    if bridge:
        page.wait('Boolean(window.api?.player && window.api?.settings)', "Desktop bridge initialization")
        exposed = page.js("""
            ['display', 'power', 'taskbar'].filter(component => Object.hasOwn(window.api, component))
        """)
        if exposed:
            raise RuntimeError(f"Native-only components exposed in WebChannel: {', '.join(exposed)}")
        print(f"{url}: display, power, and taskbar stayed off the WebChannel", flush=True)

    if remux:
        # Force the streaming path while keeping the bitrate high enough to copy both streams.
        page.wait('Boolean(window.jmpInfo && window.api?.settings)', "Desktop playback settings")
        page.js('new Promise(resolve => window.api.settings.setValue("video", "always_force_transcode", true, resolve))',
                await_result=True)
        page.wait('window.jmpInfo.settings.video.always_force_transcode === true', "streaming-only playback preference")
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
    page.wait(f"""
        Array.from(document.querySelectorAll("#itemDetailPage .nameContainer"))
            .some(heading => heading.offsetParent && heading.textContent.includes({json.dumps(title)}))
    """, "selected fixture details page")
    play_button = """
        Array.from(document.querySelectorAll("#itemDetailPage button.btnPlay"))
            .find(button => button.offsetParent)
    """
    page.wait(f"Boolean({play_button})", "visible play button")
    audio_index = None
    if alternate_audio:
        audio_select = 'Array.from(document.querySelectorAll("#itemDetailPage .selectAudio")).find(select => select.offsetParent)'
        audio_index = page.wait(f"({audio_select})?.options[1]?.value", "second audio track option")
        page.js(f"""
            const audioSelect = {audio_select};
            audioSelect.value = {json.dumps(audio_index)};
            audioSelect.dispatchEvent(new Event("change", {{ bubbles: true }}));
        """)
    subtitle_index = None
    if subtitle:
        subtitle_index = page.wait("""
            Array.from(document.querySelectorAll("#itemDetailPage .selectSubtitles"))
                .find(select => select.offsetParent)?.querySelector('option[value]:not([value="-1"]):not([value=""])')?.value
        """, f"{subtitle} subtitle option")
        page.js(f"""
            const subtitleSelect = Array.from(document.querySelectorAll("#itemDetailPage .selectSubtitles"))
                .find(select => select.offsetParent);
            subtitleSelect.value = {json.dumps(subtitle_index)};
            subtitleSelect.dispatchEvent(new Event("change", {{ bubbles: true }}));
        """)
    page.js(f"({play_button}).click()")

    position = "new Promise(resolve => window.api.player.getPosition(resolve))"
    first_position = page.wait(f"({position}).then(value => Number(value) > 1000 && Number(value))",
                               "mpv playing past one second", await_result=True)
    page.wait(f"({position}).then(value => Number(value) > {first_position} + 300)",
              "mpv playback position advancing", await_result=True)
    expected = "Transcode" if transcode or remux else "DirectPlay"
    playback_result = "Remux" if remux else expected
    codec_check = ""
    if remux:
        codec_check = " && session.TranscodingInfo?.IsVideoDirect && session.TranscodingInfo?.IsAudioDirect"
    elif transcode:
        codec_check = " && session.TranscodingInfo?.IsVideoDirect === false"
    subtitle_check = (f" && session.PlayState?.SubtitleStreamIndex === {int(subtitle_index)}"
                      if subtitle_index is not None else "")
    audio_check = (f" && session.PlayState?.AudioStreamIndex === {int(audio_index)}"
                   if audio_index is not None else "")
    session_id = page.wait(f"""
        (async () => {{
            const client = window.ApiClient;
            const sessions = await client.getSessions({{ deviceId: client.deviceId() }});
            return sessions.find(session =>
                session.NowPlayingItem?.Id === {json.dumps(item_id)} &&
                session.PlayState?.PlayMethod === {json.dumps(expected)}{subtitle_check}{audio_check}{codec_check}
            )?.Id;
        }})()
    """, f"server session reporting {playback_result}", await_result=True)
    login = "Quick Connect" if quick_connect else "password sign-in"
    track = f" with {subtitle} subtitle selected" if subtitle else ""
    print(f"{url}: trusted HTTPS, {login}, and mpv {playback_result}{track} passed", flush=True)
    if alternate_audio:
        print(f"{url}: server reported the selected second audio track", flush=True)

    if remote_control:
        verify_remote_control(page, url, username, password, session_id, position, item_id)
    elif not close_during_playback:
        page.js("window.api.player.stop()")
        time.sleep(2)
    try:
        page.js("window.api.system.exit()")
    except websocket.WebSocketConnectionClosedException:
        pass  # The application can close the connection before replying.


def smoke(binary, url, username, password, *, artwork, **options):
    port = loopback_port()
    with tempfile.TemporaryDirectory(prefix="jellyfin-desktop-smoke-") as scratch:
        log = pathlib.Path(scratch) / "app.log"
        config = pathlib.Path(scratch) / "config"
        runtime = pathlib.Path(scratch) / "runtime"
        cache = pathlib.Path(scratch) / "cache"
        runtime.mkdir(mode=0o700)
        with log.open("w") as output, subprocess.Popen(
            [str(binary), "--config-dir", str(config), "--windowed", "--log-level", "debug",
             "--remote-debugging-port", f"127.0.0.1:{port}"],
            stdout=output, stderr=subprocess.STDOUT,
            env={**os.environ, "XDG_RUNTIME_DIR": str(runtime), "XDG_CACHE_HOME": str(cache)},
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
                if artwork:
                    lines = log.read_text(errors="replace").splitlines()
                    if not any("AlbumArtProvider:" in line and ("cache miss" in line or "cache hit" in line)
                               and url + "Items/" in line for line in lines):
                        raise RuntimeError("Native artwork did not arrive through the fixture prefix")
                    print(f"{url}: native artwork loaded through the server path prefix", flush=True)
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
    parser.add_argument("--fixture", choices=("jf10", "jf12"),
                        help="Test a single server fixture. The default tests both.")
    parser.add_argument("--username", default="fixture-admin")
    parser.add_argument("--password-file", type=pathlib.Path,
                        help="Private file containing the disposable fixture account password")
    parser.add_argument("--close-during-playback", action="store_true")
    parser.add_argument("--quick-connect", action="store_true",
                        help="Sign in with Quick Connect and authorize it using a second fixture session")
    playback = parser.add_mutually_exclusive_group()
    playback.add_argument("--transcode", action="store_true",
                          help="Use a low playback bitrate and verify the server reports Transcode")
    playback.add_argument("--remux", action="store_true",
                          help="Force streaming and verify that the server copies the video and audio streams")
    parser.add_argument("--subtitle", choices=("text", "graphical"),
                        help="Select a subtitle and verify the server reports the selected stream")
    parser.add_argument("--alternate-audio", action="store_true",
                        help="Verify that the server reports the second audio track of Playback Baseline")
    parser.add_argument("--remote-control", action="store_true",
                        help="Control playback from a second fixture session and verify resume reporting")
    parser.add_argument("--cancel-first", action="store_true",
                        help="Cancel a connection attempt before connecting to each fixture")
    parser.add_argument("--artwork", action="store_true",
                        help="Verify that native artwork loads through the fixture's URL path prefix")
    parser.add_argument("--bridge", action="store_true",
                        help="Check that native-only display, power, and taskbar stay off the WebChannel")
    args = parser.parse_args()
    if not args.binary.is_file():
        parser.error(f"Desktop binary does not exist: {args.binary}")
    if args.close_during_playback and args.remote_control:
        parser.error("Choose either --close-during-playback or --remote-control.")
    if args.alternate_audio and args.subtitle == "graphical":
        parser.error("Playback Graphical has one audio track. Use the baseline title for --alternate-audio.")
    password = (args.password_file.read_text().rstrip("\r\n") if args.password_file
                else getpass.getpass("Disposable fixture account password: "))
    fixtures = (args.fixture,) if args.fixture else ("jf10", "jf12")
    for fixture in fixtures:
        smoke(args.binary.resolve(), f"https://localhost:{args.port}/{fixture}/",
              args.username, password, artwork=args.artwork, close_during_playback=args.close_during_playback,
              quick_connect=args.quick_connect, transcode=args.transcode, remux=args.remux, subtitle=args.subtitle,
              remote_control=args.remote_control, cancel_first=args.cancel_first, bridge=args.bridge,
              alternate_audio=args.alternate_audio)


if __name__ == "__main__":
    main()
