#!/usr/bin/env python3
"""A stand-in Chromecast for testing Jellyfin Desktop's cast sender.

It advertises _googlecast._tcp with mDNS, accepts the Cast V2 TLS channel,
pretends to run the Jellyfin receiver app, and checks the commands the
sender relays on urn:x-cast:com.connectsdk. For PlayNow it fetches the item
from the server address and token it was given, the same first request the
real receiver makes, and reports playback start and progress back.

It never prints the access token. It writes one JSON line per event to
--events (or stdout), for scripted checks.

Requires: zeroconf (pip install zeroconf). Needs a certificate and key in PEM
form; any self-signed pair works because senders do not verify receivers.
"""

import argparse
import json
import socket
import ssl
import struct
import sys
import threading
import time
import urllib.error
import urllib.request

from zeroconf import ServiceInfo, Zeroconf

CONNECTION_NS = "urn:x-cast:com.google.cast.tp.connection"
HEARTBEAT_NS = "urn:x-cast:com.google.cast.tp.heartbeat"
RECEIVER_NS = "urn:x-cast:com.google.cast.receiver"
APP_NS = "urn:x-cast:com.connectsdk"
REQUIRED_FIELDS = ("command", "serverAddress", "accessToken", "userId", "deviceId", "serverId")


# ---- protobuf framing ------------------------------------------------------

def _varint(value):
    out = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        if value:
            out.append(byte | 0x80)
        else:
            out.append(byte)
            return bytes(out)


def _string(field, text):
    data = text.encode()
    return _varint(field << 3 | 2) + _varint(len(data)) + data


def encode(source, destination, namespace, payload):
    body = (_varint(1 << 3) + _varint(0) + _string(2, source) + _string(3, destination)
            + _string(4, namespace) + _varint(5 << 3) + _varint(0) + _string(6, payload))
    return struct.pack(">I", len(body)) + body


def decode(body):
    fields = {}
    pos = 0
    while pos < len(body):
        key, pos = _read_varint(body, pos)
        number, wire = key >> 3, key & 7
        if wire == 0:
            value, pos = _read_varint(body, pos)
        elif wire == 2:
            length, pos = _read_varint(body, pos)
            value = body[pos:pos + length].decode()
            pos += length
        else:
            raise ValueError("unexpected wire type")
        fields[number] = value
    return fields.get(2, ""), fields.get(3, ""), fields.get(4, ""), fields.get(6, "")


def _read_varint(data, pos):
    shift = result = 0
    while True:
        byte = data[pos]
        pos += 1
        result |= (byte & 0x7F) << shift
        if not byte & 0x80:
            return result, pos
        shift += 7


def read_frame(conn):
    header = _read_exact(conn, 4)
    if header is None:
        return None
    (length,) = struct.unpack(">I", header)
    if length > 65536:
        raise ValueError("oversized frame")
    return decode(_read_exact(conn, length))


def _read_exact(conn, count):
    data = b""
    while len(data) < count:
        chunk = conn.recv(count - len(data))
        if not chunk:
            return None
        data += chunk
    return data


# ---- receiver ----------------------------------------------------------------

class Receiver:
    def __init__(self, conn, args, log):
        self.conn = conn
        self.args = args
        self.log = log
        self.app_running = False
        self.app_started = 0.0
        self.transport = "web-jellyfin-1"
        self.volume = 0.5
        self.muted = False
        self.lock = threading.Lock()
        self.playing = None
        self.position = 0
        self.paused = False
        self.tracks = {}
        self.repeat_mode = "RepeatNone"

    def send(self, source, namespace, payload):
        with self.lock:
            self.conn.sendall(encode(source, "sender-0", namespace, json.dumps(payload)))

    def status(self, request_id=0):
        apps = []
        if self.app_running:
            namespaces = [{"name": APP_NS}] if self.namespace_ready() else []
            apps.append({"appId": self.args.app_id, "sessionId": "fake-session", "transportId": self.transport,
                         "displayName": "Jellyfin", "namespaces": namespaces})
        self.send("receiver-0", RECEIVER_NS, {
            "type": "RECEIVER_STATUS", "requestId": request_id,
            "status": {"applications": apps, "volume": {"level": self.volume, "muted": self.muted}}})

    def namespace_ready(self):
        # With --namespace-delay the app is listed for a while before it has
        # registered its namespace, as a slow-starting receiver app is.
        return time.monotonic() - self.app_started >= self.args.namespace_delay

    def run(self):
        threading.Thread(target=self.progress_loop, daemon=True).start()
        while True:
            frame = read_frame(self.conn)
            if frame is None:
                self.log("disconnected")
                return
            source, destination, namespace, payload = frame
            message = json.loads(payload) if payload else {}
            kind = message.get("type")
            if namespace == HEARTBEAT_NS and kind == "PING":
                self.send(destination, HEARTBEAT_NS, {"type": "PONG"})
            elif namespace == CONNECTION_NS:
                self.log("connection", kind=kind, destination=destination)
            elif namespace == RECEIVER_NS:
                self.receiver_message(kind, message)
            elif namespace == APP_NS and destination == self.transport:
                if self.namespace_ready():
                    self.app_message(message)
                else:
                    self.log("dropped early", command=message.get("command"))

    def receiver_message(self, kind, message):
        request_id = message.get("requestId", 0)
        if kind == "GET_STATUS":
            self.status(request_id)
        elif kind == "LAUNCH":
            self.log("launch", appId=message.get("appId"))
            self.app_running = message.get("appId") == self.args.app_id
            if self.app_running:
                self.app_started = time.monotonic()
                self.status(request_id)
            else:
                self.send("receiver-0", RECEIVER_NS, {"type": "LAUNCH_ERROR", "requestId": request_id,
                                                      "reason": "NOT_FOUND"})
        elif kind == "STOP":
            self.log("stop")
            self.app_running = False
            self.playing = None
            self.status(request_id)
        elif kind == "SET_VOLUME":
            volume = message.get("volume", {})
            self.volume = volume.get("level", self.volume)
            self.muted = volume.get("muted", self.muted)
            self.log("volume", level=self.volume, muted=self.muted)
            self.status(request_id)

    def app_message(self, message):
        command = message.get("command")
        missing = [name for name in REQUIRED_FIELDS if not message.get(name)]
        self.log("command", command=command, missing=missing,
                 serverAddress=message.get("serverAddress"), receiverName=message.get("receiverName"),
                 items=[item.get("Id") for item in message.get("options", {}).get("items", [])],
                 options={k: v for k, v in message.get("options", {}).items() if k != "items"})
        if missing:
            self.send(self.transport, APP_NS, {"type": "connectionerror"})
            return
        if command in ("PlayNow", "PlayNext", "PlayLast", "Shuffle", "InstantMix"):
            self.play(message)
        elif command == "Stop" and self.playing:
            state = self.state()
            self.playing = None
            self.send(self.transport, APP_NS, {"type": "playbackstop", "data": state})
        elif command in ("Pause", "PlayPause", "Unpause") and self.playing:
            self.paused = command == "Pause" or (command == "PlayPause" and not self.paused)
            self.send(self.transport, APP_NS, {"type": "pause" if self.paused else "unpause", "data": self.state()})
        elif command == "Seek" and self.playing:
            self.position = int(float(message["options"]["position"]) * 10_000_000)
            self.send(self.transport, APP_NS, {"type": "timeupdate", "data": self.state()})
        elif command in ("SetAudioStreamIndex", "SetSubtitleStreamIndex") and self.playing:
            # A real receiver restarts the stream with the new track and
            # reports it in its state.
            self.tracks[command[3:]] = int(message["options"]["index"])
            self.send(self.transport, APP_NS, {"type": "playbackprogress", "data": self.state()})
        elif command == "SetRepeatMode":
            self.repeat_mode = message["options"]["RepeatMode"]
            if self.playing:
                self.send(self.transport, APP_NS, {"type": "repeatmodechange", "data": self.state()})

    def play(self, message):
        item_id = message["options"]["items"][0]["Id"]
        url = f"{message['serverAddress'].rstrip('/')}/Items/{item_id}?userId={message['userId']}"
        request = urllib.request.Request(url, headers={
            "Authorization": f'MediaBrowser Client="Fake Cast", Device="Fake Cast", DeviceId="fake-cast", '
                             f'Version="1", Token="{message["accessToken"]}"'})
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        try:
            with opener.open(request, timeout=10) as response:
                item = json.load(response)
            self.log("item fetch", status=response.status)
        except (urllib.error.URLError, OSError, ValueError) as error:
            self.log("item fetch", error=type(error).__name__, detail=str(getattr(error, "code", "")))
            self.send(self.transport, APP_NS, {"type": "playbackerror", "data": "NoCompatibleStream"})
            return
        self.playing = {key: item.get(key) for key in ("Id", "Name", "MediaType", "Type", "RunTimeTicks",
                                                           "ServerId", "ImageTags", "MediaStreams")}
        self.position = 0
        self.paused = False
        streams = item.get("MediaStreams") or []
        self.tracks = {"AudioStreamIndex": next((m["Index"] for m in streams if m.get("Type") == "Audio"), None),
                       "SubtitleStreamIndex": -1}
        self.send(self.transport, APP_NS, {"type": "playbackstart", "data": self.state()})

    def state(self):
        return {
            "ItemId": self.playing["Id"],
            "NowPlayingItem": self.playing,
            "PlayState": {"PositionTicks": self.position, "IsPaused": self.paused, "VolumeLevel": int(self.volume * 100),
                          "IsMuted": self.muted, "CanSeek": True, "RepeatMode": self.repeat_mode,
                          **self.tracks},
        }

    def progress_loop(self):
        while True:
            time.sleep(1)
            if self.playing and not self.paused:
                self.position += 10_000_000
                runtime = self.playing.get("RunTimeTicks")
                try:
                    if runtime and self.position >= runtime:
                        # The end of the item: a real receiver reports a stop.
                        self.position = runtime
                        state = self.state()
                        self.playing = None
                        self.send(self.transport, APP_NS, {"type": "playbackstop", "data": state})
                        self.log("ended")
                    else:
                        self.send(self.transport, APP_NS, {"type": "playbackprogress", "data": self.state()})
                except OSError:
                    return


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cert", required=True)
    parser.add_argument("--key", required=True)
    parser.add_argument("--address", required=True, help="IPv4 address to advertise and listen on")
    parser.add_argument("--port", type=int, default=8009)
    parser.add_argument("--name", default="Fake Cast TV")
    parser.add_argument("--app-id", default="F007D354")
    parser.add_argument("--events", help="file to append JSON event lines to")
    parser.add_argument("--namespace-delay", type=float, default=0.0, metavar="SECONDS",
                        help="list the launched app without its message namespace for this long, "
                             "and drop app messages sent before then")
    args = parser.parse_args()

    out = open(args.events, "a", buffering=1) if args.events else sys.stdout

    def log(event, **fields):
        out.write(json.dumps({"event": event, **fields}) + "\n")
        out.flush()

    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(args.cert, args.key)
    server = socket.create_server((args.address, args.port))

    zeroconf = Zeroconf(interfaces=[args.address])
    info = ServiceInfo(
        "_googlecast._tcp.local.", "FakeCast-1234._googlecast._tcp.local.",
        addresses=[socket.inet_aton(args.address)], port=args.port,
        properties={"id": "fakecast1234", "fn": args.name, "md": "Fake Cast", "ve": "05", "ca": "4101"},
        server="fakecast-1234.local.")
    zeroconf.register_service(info)
    log("ready", name=args.name)

    try:
        while True:
            conn, _ = server.accept()
            try:
                tls = context.wrap_socket(conn, server_side=True)
            except (ssl.SSLError, OSError) as error:
                log("tls error", error=str(error))
                continue
            log("connected")
            threading.Thread(target=Receiver(tls, args, log).run, daemon=True).start()
    except KeyboardInterrupt:
        pass
    finally:
        zeroconf.unregister_service(info)
        zeroconf.close()


if __name__ == "__main__":
    main()
