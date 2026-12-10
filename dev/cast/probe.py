#!/usr/bin/env python3
"""Run a browser-free Jellyfin Cast check on a local receiver."""

import argparse
from contextlib import contextmanager
from getpass import getpass
import ipaddress
import json
import logging
from queue import Empty, Queue
import socket
import ssl
from threading import Event
from time import monotonic, sleep
from urllib.error import HTTPError
from urllib.parse import urlencode, urlsplit
from urllib.request import HTTPRedirectHandler, ProxyHandler, Request, build_opener
from uuid import uuid4

import certifi
import pychromecast
from pychromecast import IDLE_APP_ID
from pychromecast.config import APP_MEDIA_RECEIVER
from pychromecast.controllers import BaseController
from pychromecast.error import PyChromecastError


NAMESPACE = "urn:x-cast:com.connectsdk"
ITEM_FIELDS = ("Id", "Name", "Type", "MediaType", "IsFolder")
RECEIVER_ORIGIN = "https://apps.jellyfin.org"
REFERENCE_VIDEO = ("https://storage.googleapis.com/cpe-sample-media/content/"
                   "big_buck_bunny/prog/big_buck_bunny_prog.mp4")
# Receiver app IDs the Jellyfin server registers by default.
RECEIVER_CHANNELS = {"F007D354": "Stable", "6F511C87": "Unstable"}
# The Jellyfin receiver identifies itself to the server with this client name.
RECEIVER_CLIENT = "chromecast"
CGNAT = ipaddress.ip_network("100.64.0.0/10")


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


def classify_address(address):
    """Describe whether a receiver on the home network can usually reach an address."""
    ip = ipaddress.ip_address(address)
    if ip.is_loopback:
        return "loopback", "Only this PC can use it. The receiver cannot."
    if ip.version == 4 and ip in CGNAT:
        return "cgnat", ("It is in 100.64.0.0/10, which VPNs such as Tailscale use. "
                         "The receiver is usually not on that VPN.")
    if ip.is_link_local:
        return "link-local", "Link-local addresses often do not work across a home router."
    if ip.is_private:
        return "private", None
    return "public", ("The receiver must reach this public address from inside your network. "
                      "That needs NAT loopback (hairpinning) on the router or split DNS.")


def check_server_address(url, resolve=socket.getaddrinfo):
    """Print what the receiver must do to reach the server. Never prints the address."""
    parts = urlsplit(url)
    host = parts.hostname
    warnings = 0
    if host.endswith(".local"):
        print("Server address check: the host name ends in .local. Cast receivers often "
              "cannot resolve mDNS names. Try the server's LAN IP address.")
        warnings += 1
    try:
        addresses = {info[4][0] for info in resolve(host, parts.port or (443 if parts.scheme == "https" else 80),
                                                    type=socket.SOCK_STREAM)}
    except OSError:
        print("Server address check: this PC could not resolve the server's host name.")
        return warnings + 1
    kinds = sorted({classify_address(address) for address in addresses})
    for kind, note in kinds:
        print(f"Server address check: resolves to a {kind} address on this PC.")
        if note:
            print(f"  {note}")
            warnings += 1
    if parts.scheme == "http":
        print("Server address check: plain HTTP. The receiver does not need a certificate, "
              "but anyone on the network can read the session token.")
    return warnings


def certificate_problem(url, connect=socket.create_connection, cafile=None):
    """Validate HTTPS the strict way a Cast receiver does.

    Cast receivers trust only public certificate authorities and do not download
    missing intermediate certificates. Validate against Mozilla's public bundle
    without the operating system's store, so a private CA installed on this PC
    or an incomplete chain shows up here. Returns None when the check passes.
    """
    parts = urlsplit(url)
    if parts.scheme != "https":
        return None
    context = ssl.create_default_context(cafile=cafile or certifi.where())
    try:
        with connect((parts.hostname, parts.port or 443), timeout=10) as raw:
            with context.wrap_socket(raw, server_hostname=parts.hostname):
                return None
    except ssl.SSLCertVerificationError as error:
        reason = error.verify_message or "certificate verification failed"
        hints = {
            "self-signed certificate": "The server uses a self-signed certificate.",
            "self-signed certificate in certificate chain": (
                "The certificate comes from a private certificate authority."),
            "unable to get local issuer certificate": (
                "The issuer is not a public certificate authority, or the server does not "
                "send its intermediate certificate."),
            "certificate has expired": "The certificate has expired.",
        }
        if "Hostname mismatch" in reason or "IP address mismatch" in reason:
            return "The certificate does not match the server's host name."
        return hints.get(reason, f"Certificate verification failed: {reason}.")
    except ssl.SSLError:
        return "The TLS handshake failed."
    except OSError:
        return "This PC could not open a TLS connection to the server."


def receiver_sessions(api, probe_device_id):
    """Return Jellyfin sessions the receiver created with the shared token.

    When it receives its first command, the Jellyfin receiver downloads a
    bitrate test from the server and then reports its capabilities. Only that
    report and later playback reports create a server session. Item and
    PlaybackInfo requests do not. A session with the receiver's client name
    proves that the receiver reached the server with the token.
    """
    sessions = api.request("Sessions") or []
    found = {}
    for session in sessions:
        client = (session.get("Client") or "").lower()
        if RECEIVER_CLIENT in client and session.get("DeviceId") != probe_device_id:
            found[session.get("Id")] = {
                "last": session.get("LastActivityDate"),
                "playing": bool(session.get("NowPlayingItem")),
            }
    return found


def report_receiver_reach(before, after):
    """Explain the server-side evidence after the receiver failed to report playback."""
    new = {key: value for key, value in after.items()
           if key not in before or before[key]["last"] != value["last"]}
    if not new:
        print("Jellyfin received no session report from the receiver after PlayNow.")
        print("  The receiver's bitrate test and capability report did not complete, so it most "
              "likely could not reach or trust the server address. Check the address and "
              "certificate notes above.")
        return "unreached"
    if any(value["playing"] for value in new.values()):
        print("Jellyfin reports the receiver is playing. The receiver's events did not reach the probe.")
        return "playing"
    print("The receiver reached Jellyfin with the shared token, but playback did not start.")
    print("  Check the server log for the receiver's item, PlaybackInfo, and stream requests.")
    return "reached"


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
        # Chromium writes the Web sender's JSON string directly to payload_utf8.
        # PyChromecast encodes its argument, so pass the object here to produce
        # the same single JSON document on the wire.
        payload = {**context, "command": command, "options": options}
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


def check_receiver_preflight(api, item_id):
    checks = ((f"Items/{item_id}", "GET", {"authorization"}),
              (f"Items/{item_id}/PlaybackInfo", "POST", {"authorization", "content-type"}))
    for route, method, headers in checks:
        request = Request(f"{api.url}/{route}", method="OPTIONS", headers={
            "Origin": RECEIVER_ORIGIN,
            "Access-Control-Request-Method": method,
            "Access-Control-Request-Headers": ",".join(sorted(headers)),
        })
        try:
            with api.opener.open(request, timeout=10) as response:
                allowed_origin = response.headers.get("Access-Control-Allow-Origin")
                allowed_methods = response.headers.get("Access-Control-Allow-Methods", "")
                allowed_headers = response.headers.get("Access-Control-Allow-Headers", "")
        except HTTPError as error:
            print(f"Receiver CORS preflight for {method}: HTTP {error.code}.")
            continue
        except OSError:
            print(f"Receiver CORS preflight for {method}: server could not be reached from this PC.")
            continue

        methods = {value.strip().upper() for value in allowed_methods.split(",")}
        allowed = {value.strip().lower() for value in allowed_headers.split(",")}
        # Authorization must be named explicitly even when other headers use '*'.
        origin_ok = allowed_origin in (RECEIVER_ORIGIN, "*")
        methods_ok = method in methods or "*" in methods
        headers_ok = "authorization" in allowed and (headers <= allowed or "*" in allowed)
        if origin_ok and methods_ok and headers_ok:
            print(f"Receiver CORS preflight for {method}: allowed.")
        else:
            missing = [label for label, ok in (("origin", origin_ok), ("method", methods_ok),
                                                ("request headers", headers_ok)) if not ok]
            print(f"Receiver CORS preflight for {method}: missing allowance for {', '.join(missing)}.")


def show_media_status(cast):
    if not cast.media_controller.is_active:
        print("No standard Cast media channel is active.")
        return
    received = Event()

    def on_status(success, _response):
        if success:
            received.set()

    try:
        cast.media_controller.update_status(callback_function=on_status)
        if received.wait(5):
            status = cast.media_controller.status
            if status and status.player_state in ("BUFFERING", "IDLE", "PAUSED", "PLAYING", "LOADING"):
                print(f"Standard Cast media status: {status.player_state}.")
                if status.idle_reason in ("CANCELLED", "ERROR", "FINISHED", "INTERRUPTED"):
                    print(f"Standard Cast idle reason: {status.idle_reason}.")
                return
    except PyChromecastError:
        pass
    print("No standard Cast media state reported.")


def test_reference_media(cast):
    print("Testing Google's public sample video with the Default Media Receiver.")
    controller = cast.media_controller
    try:
        cast.start_app(APP_MEDIA_RECEIVER)
        controller.play_media(REFERENCE_VIDEO, "video/mp4", stream_type="BUFFERED")
        deadline = monotonic() + 35
        while monotonic() < deadline:
            status = controller.status
            if status and status.player_state == "PLAYING":
                print("The Default Media Receiver reported PLAYING. Check the TV for picture and sound.")
                input("Press Enter to stop the sample: ")
                controller.stop()
                return
            if status and status.idle_reason == "ERROR":
                break
            sleep(0.2)
        show_media_status(cast)
        raise ProbeError("The Default Media Receiver did not play Google's sample video.")
    finally:
        if cast.app_id == APP_MEDIA_RECEIVER:
            cast.quit_app()


def safe_receiver_sessions(api):
    try:
        return receiver_sessions(api, api.device_id)
    except (ProbeError, OSError, ValueError):
        print("Could not read this account's Jellyfin sessions.")
        return None


def test_playback(cast, api, user, server_id, version, item):
    app_id = user.get("Configuration", {}).get("CastReceiverId")
    if not app_id:
        raise ProbeError("Jellyfin did not return a Cast receiver ID for this account.")
    print(f"Jellyfin receiver version: {RECEIVER_CHANNELS.get(app_id.upper(), 'custom')}.")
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
        before = safe_receiver_sessions(api)
        controller.send_command(context, "Identify", {})
        controller.send_command(context, "PlayNow", {"items": [stub], "startPositionTicks": 0})
        try:
            controller.wait_for("playbackstart")
        except ProbeError:
            show_media_status(cast)
            after = safe_receiver_sessions(api)
            if before is not None and after is not None:
                report_receiver_reach(before, after)
            raise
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


def run(discover_only, reference_media):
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
            if reference_media:
                test_reference_media(cast)
                return
            api = Jellyfin(server_url(input("Jellyfin server base URL: ")))
            check_server_address(api.url)
            problem = certificate_problem(api.url)
            if problem:
                print(f"Receiver certificate check: {problem}")
                print("  Cast receivers reject this. Use a publicly trusted certificate "
                      "with its full chain, or try the server's LAN http:// address.")
            elif api.url.startswith("https://"):
                print("Receiver certificate check: publicly trusted with a complete chain.")
            info = api.request("System/Info/Public")
            username = input("Disposable Jellyfin account: ").strip()
            if not username:
                raise ProbeError("A Jellyfin username is required.")
            with api.sign_in(username, getpass("Jellyfin password: ")) as (user, server_id):
                item = media_item(api, user["Id"], input("Search for a title: ").strip())
                check_receiver_preflight(api, item["Id"])
                if cast.app_id not in (None, IDLE_APP_ID):
                    raise ProbeError("The receiver is now in use. End its current cast and retry.")
                test_playback(cast, api, user, server_id, info["Version"], item)
        finally:
            cast.disconnect(timeout=5)
    finally:
        browser.stop_discovery()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--discover-only", action="store_true", help="List receivers without launching an app")
    mode.add_argument("--reference-media", action="store_true", help="Cast Google's public sample without Jellyfin")
    args = parser.parse_args()
    logging.disable(logging.CRITICAL)
    try:
        run(args.discover_only, args.reference_media)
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
