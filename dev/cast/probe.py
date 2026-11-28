#!/usr/bin/env python3
"""Run a browser-free Jellyfin Cast check on a local receiver."""

import argparse
from contextlib import contextmanager
from getpass import getpass
import json
import logging
from queue import Empty, Queue
from threading import Event
from time import monotonic, sleep
from urllib.error import HTTPError
from urllib.parse import urlencode, urlsplit
from urllib.request import HTTPRedirectHandler, ProxyHandler, Request, build_opener
from uuid import uuid4

import pychromecast
from pychromecast import IDLE_APP_ID
from pychromecast.controllers import BaseController
from pychromecast.error import PyChromecastError


NAMESPACE = "urn:x-cast:com.connectsdk"
ITEM_FIELDS = ("Id", "Name", "Type", "MediaType", "IsFolder")


class ProbeError(Exception):
    pass


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def server_url(value):
    url = value.strip().rstrip("/")
    parts = urlsplit(url)
    if (parts.scheme not in ("http", "https") or not parts.hostname
            or parts.username is not None or parts.query or parts.fragment):
        raise ProbeError("Enter the Jellyfin server base URL, including http:// or https://.")
    if parts.hostname in ("localhost", "127.0.0.1", "::1"):
        raise ProbeError("Use a server address the receiver can reach from its network.")
    for suffix in ("/web/index.html", "/web"):
        if url.lower().endswith(suffix):
            return url[:-len(suffix)]
    return url


class Jellyfin:
    def __init__(self, url):
        self.url = url
        self.device_id = uuid4().hex
        self.token = None
        self.opener = build_opener(ProxyHandler({}), NoRedirect())

    def request(self, route, *, method="GET", body=None):
        headers = {"Authorization": (
            'MediaBrowser Client="Jellyfin Cast Probe", Device="Cast Probe", '
            f'DeviceId="{self.device_id}", Version="1.0"'
        ), "Content-Type": "application/json"}
        if self.token:
            headers["Authorization"] += f', Token="{self.token}"'
        request = Request(
            self.url + "/" + route, headers=headers, method=method,
            data=json.dumps(body).encode() if body is not None else None,
        )
        try:
            with self.opener.open(request, timeout=15) as response:
                raw = response.read()
        except HTTPError as error:
            if 300 <= error.code < 400:
                raise ProbeError("The server redirected the probe. Enter its final base URL.") from None
            raise ProbeError(f"Jellyfin rejected the request (HTTP {error.code}).") from None
        return json.loads(raw) if raw else None

    @contextmanager
    def sign_in(self, username, password):
        result = self.request("Users/AuthenticateByName", method="POST",
                              body={"Username": username, "Pw": password})
        self.token = result["AccessToken"]
        try:
            yield result["User"], result["ServerId"]
        finally:
            try:
                self.request("Sessions/Logout", method="POST")
            except Exception:
                print("Could not sign out the test session. Remove Cast Probe in Jellyfin Devices.")
            self.token = None


class Receiver(BaseController):
    def __init__(self, app_id):
        super().__init__(NAMESPACE, supporting_app_id=app_id, app_must_match=True)
        self.events = Queue()

    def send_command(self, context, command, options):
        # Jellyfin Web passes a JSON string to the Cast sender SDK, which
        # serializes it again as the custom channel payload.
        payload = json.dumps({**context, "command": command, "options": options})
        complete = Event()
        sent = False

        def on_write(written, _response):
            nonlocal sent
            sent = written
            complete.set()

        self.send_message(payload, no_add_request_id=True, callback_function=on_write)
        if not complete.wait(5) or not sent:
            raise ProbeError(f"Could not write {command} to the Cast connection.")
        print(f"Sent {command} to the Cast connection.")

    def receive_message(self, message, data):
        # PyChromecast only decodes top-level objects. Read back the original
        # Cast payload when the receiver responds with a JSON string instead.
        if not data:
            data = message.payload_utf8
        try:
            for _ in range(2):
                if not isinstance(data, str):
                    break
                data = json.loads(data)
        except ValueError:
            return False
        if not isinstance(data, dict):
            return False
        event = data.get("type")
        if event in ("playbackstart", "playbackstop", "playbackerror", "connectionerror", "error"):
            self.events.put(event)
            return True
        return False

    def wait_for(self, expected, timeout=35):
        deadline = monotonic() + timeout
        while (remaining := deadline - monotonic()) > 0:
            try:
                event = self.events.get(timeout=remaining)
            except Empty:
                break
            if event == expected:
                return
            if event in ("playbackerror", "connectionerror", "error"):
                raise ProbeError(f"The Jellyfin receiver reported {event} while waiting for {expected}.")
        raise ProbeError(f"The receiver did not report {expected}.")


def choose(items, label, *, allow_skip=False):
    for index, item in enumerate(items, 1):
        name = item.name if label == "receiver" else item["Name"]
        print(f"{index}. {name}")
    suffix = " (Enter to finish after discovery)" if allow_skip else ""
    answer = input(f"Select {label}{suffix}: ").strip()
    if allow_skip and not answer:
        return None
    if not answer.isdecimal() or not 1 <= int(answer) <= len(items):
        raise ProbeError(f"Choose a listed {label} number.")
    return items[int(answer) - 1]


def media_item(api, user_id, search):
    query = urlencode({"UserId": user_id, "Recursive": "true", "MediaTypes": "Video",
                       "IsFolder": "false", "SearchTerm": search, "Limit": 15})
    items = api.request(f"Items?{query}")["Items"]
    if not items:
        raise ProbeError("No matching playable titles were found.")
    return choose(items, "title")


def test_playback(cast, api, user, server_id, version, item):
    app_id = user.get("Configuration", {}).get("CastReceiverId")
    if not app_id:
        raise ProbeError("Jellyfin did not return a Cast receiver ID for this account.")
    controller = Receiver(app_id)
    cast.register_handler(controller)
    context = {
        "userId": user["Id"], "deviceId": api.device_id, "accessToken": api.token,
        "serverAddress": api.url, "serverId": server_id, "serverVersion": version,
        "receiverName": cast.name,
    }
    stub = {key: item[key] for key in ITEM_FIELDS if key in item} | {"ServerId": server_id}
    try:
        cast.start_app(app_id)
        deadline = monotonic() + 20
        while monotonic() < deadline:
            status = cast.status
            if status and status.app_id == app_id and NAMESPACE in status.namespaces:
                break
            sleep(0.2)
        else:
            raise ProbeError("The Jellyfin receiver did not open its Cast message channel.")
        print("Jellyfin receiver launched.")
        controller.send_command(context, "Identify", {})
        controller.send_command(context, "PlayNow", {"items": [stub], "startPositionTicks": 0})
        controller.wait_for("playbackstart")
        print("Receiver reported playback started. Check the TV for picture and sound.")
        input("Press Enter to stop playback: ")
        controller.send_command(context, "Stop", {})
        controller.wait_for("playbackstop", timeout=15)
        print("Receiver reported playback stopped.")
    finally:
        if cast.app_id == app_id:
            try:
                cast.quit_app()
            except PyChromecastError:
                print("Could not close the Jellyfin receiver app. End the session on the receiver.")


def run(discover_only):
    print("Looking for Cast receivers on this network…", flush=True)
    casts, browser = pychromecast.get_chromecasts(tries=1, timeout=5)
    try:
        if not casts:
            raise ProbeError("No Cast receivers were discovered on this network.")
        print(f"Discovered {len(casts)} Cast receiver(s).")
        if discover_only:
            for cast in casts:
                print(cast.name)
            return
        cast = choose(casts, "receiver", allow_skip=True)
        if cast is None:
            return
        try:
            cast.wait(timeout=15)
            print("Connected to the selected receiver.")
            if cast.app_id not in (None, IDLE_APP_ID):
                raise ProbeError("The receiver is in use. End its current cast and retry.")
            api = Jellyfin(server_url(input("Jellyfin server base URL: ")))
            info = api.request("System/Info/Public")
            username = input("Disposable Jellyfin account: ").strip()
            if not username:
                raise ProbeError("A Jellyfin username is required.")
            with api.sign_in(username, getpass("Jellyfin password: ")) as (user, server_id):
                item = media_item(api, user["Id"], input("Search for a title: ").strip())
                if cast.app_id not in (None, IDLE_APP_ID):
                    raise ProbeError("The receiver is now in use. End its current cast and retry.")
                test_playback(cast, api, user, server_id, info["Version"], item)
        finally:
            cast.disconnect(timeout=5)
    finally:
        browser.stop_discovery()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--discover-only", action="store_true", help="List receivers without launching an app")
    args = parser.parse_args()
    logging.disable(logging.CRITICAL)
    try:
        run(args.discover_only)
    except (EOFError, KeyboardInterrupt):
        print("\nCast probe ended.")
        return 1
    except ProbeError as error:
        print(f"Cast probe: {error}")
        return 1
    except (OSError, ValueError, KeyError, PyChromecastError) as error:
        print(f"Cast probe could not complete the current step ({type(error).__name__}).")
        return 1
    if not args.discover_only:
        print("Cast probe complete.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
