# Chromecast tools

Desktop has its own Cast sender (`src/cast`, `native/desktopCastPlayer.js`).
This folder holds the standalone probe for diagnosing receivers, and a fake
receiver for testing the Desktop sender without a TV. The design is in
[cast-options.md](../../docs/specs/cast-options.md#native-sender-in-desktop-implemented).

## Jellyfin Cast probe for Windows

The probe uses PyChromecast to test discovery, connection, and the Jellyfin
receiver's playback messages over your local network. Run it on a PC that can
reach the receiver and the Jellyfin server.

1. Extract the `jellyfin-cast-probe-windows` CI artifact and run
   `Jellyfin Cast Probe.exe`. Keep YouTube and other sessions disconnected while
   testing playback.
2. The probe lists receivers it discovers. Press Enter to finish after
   discovery, or select your receiver to try playback.
3. Use the Jellyfin server's network URL, including any reverse proxy path.
   Use HTTPS if your server supports it and sign in with a disposable Jellyfin
   account. The password is entered with hidden input.
4. Search for a playable title and choose a result. If the receiver reports
   playback started, check for picture and sound on the TV. Press Enter to
   stop playback. The probe attempts to close its receiver app and signs out
   the test session afterward.

Report the last stage that succeeded and any short error message printed by
the probe. After sending `PlayNow`, the probe waits up to 35 seconds for the
receiver to report playback. It checks the server's browser-style CORS
preflights from this PC and asks for standard Cast media state on failure.
These preflights do not test the receiver's own network connection.
The probe sends session credentials to the selected Jellyfin receiver,
as Jellyfin Web does. It never prints the token, message payload, server
address, or IP addresses.

### Reading the receiver checks

The Jellyfin receiver looks up the title on your server before it shows
**Loading**. If that lookup fails, the receiver reports nothing and the TV stays
on **Ready to Cast**. The probe adds three checks to tell the causes apart.

| Probe line | Meaning |
| --- | --- |
| `Server address check: resolves to a cgnat address` | The address belongs to a VPN such as Tailscale. The TV is usually not on the VPN. Use the server's LAN address. |
| `Server address check: the host name ends in .local` | Cast receivers often cannot resolve mDNS names. Use the LAN IP address. |
| `Server address check: resolves to a public address` | The TV must reach your public address from inside the network. That needs NAT loopback on the router or split DNS. |
| `Receiver certificate check: …` | Cast receivers trust only public certificate authorities and do not download missing intermediate certificates. A self-signed certificate, a private CA installed on this PC, an expired certificate, a host name mismatch, or a missing intermediate certificate stops the receiver. |
| `Jellyfin received no session report from the receiver after PlayNow.` | The TV did not complete its first requests to the server (a bitrate test, then a capability report). It most likely cannot reach or trust the address it was given. Fix the address or certificate first. |
| `The receiver reached Jellyfin with the shared token, but playback did not start.` | Networking and TLS work. The failure is in item lookup, PlaybackInfo, or the stream. Check the server log. |
| `Jellyfin reports the receiver is playing.` | Playback started but the receiver's events did not reach the probe. |

If Jellyfin received no session report, run the probe again and enter the
server's LAN address, for example `http://192.168.1.20:8096`. If that plays,
the original address or its certificate is the cause.

The server check reads this account's own sessions. When the receiver
reports its capabilities with the shared token, Jellyfin lists a session with
the client name `Chromecast`. Item and PlaybackInfo requests do not create a
session, so the check covers the receiver's first two server requests. The probe compares the session list before `Identify` and after
the timeout, so an older receiver session from an earlier attempt does not
count.

If playback stalls, run `& '.\Jellyfin Cast Probe.exe' --reference-media`
from PowerShell in the extracted folder. This asks the Default Media Receiver
to play Google's public reference video without contacting Jellyfin or
using your Jellyfin account. Report whether the video plays on the same TV.

To run the source instead, use Python 3.12 and install
`dev/cast/requirements.txt` in a virtual environment. Run
`python dev/cast/probe.py --discover-only` for a discovery-only test or omit the
flag for interactive playback.

## Testing the Desktop sender without a TV

`fake_receiver.py` advertises a Chromecast called **Fake Cast TV** with mDNS,
accepts the Cast channel, pretends to run the Jellyfin receiver, and checks
every relayed command for the fields the real receiver requires. For
`PlayNow` it fetches the item from the server address with the token it was
sent, like the real receiver's first request, then reports playback start and
progress. It acts on pause, seek, audio and subtitle track, repeat mode and
volume and reports the result in its state, and reports a stop when the item
reaches its end. It writes one JSON line per event and never prints the token.

`smoke-cast.py` starts Desktop with a temporary profile, signs in, casts a
movie to the fake receiver from Jellyfin Web's **Play On** menu, pauses, and
ends the session with **Disconnect → Yes**, checking each step on the
receiver's event log. It reuses the helpers in
[`dev/compat/smoke-desktop.py`](../compat/smoke-desktop.py), and needs a
server with one movie and an account for it.

```bash
python3 -m venv /tmp/castenv && /tmp/castenv/bin/pip install zeroconf websocket-client
openssl req -x509 -newkey rsa:2048 -nodes -days 30 -subj "/CN=fake-cast" -keyout /tmp/fake-cast.key -out /tmp/fake-cast.crt
/tmp/castenv/bin/python dev/cast/fake_receiver.py --cert /tmp/fake-cast.crt --key /tmp/fake-cast.key --address <this machine's LAN IPv4> --events /tmp/cast-events.jsonl &
xvfb-run -a /tmp/castenv/bin/python dev/cast/smoke-cast.py build/src/jellyfin-desktop --url http://127.0.0.1:8096/ --username <user> --events /tmp/cast-events.jsonl
```

Use an address the server can be reached from and that is not loopback: the
sender only queries multicast-capable interfaces. In a container without a
GPU or sandbox support, also set `QTWEBENGINE_CHROMIUM_FLAGS="--no-sandbox --disable-gpu"`
and `QT_QPA_PLATFORM=xcb`.

`smoke-cast-osd.py` covers the video player screen. It plays the first movie
on Desktop, moves it to the fake receiver with the cast button in the player
screen (which stays open), and then uses that screen: the timeline and
**Ends at**, pause, the seek bar, rewind and fast forward, the chapter
buttons, the audio and subtitle menus (a track and **Off**), the settings
menu's repeat mode, volume, mute, and the space, arrow, `m`, `<`, `>`,
Page Up and Page Down keys. It fails on any script error in the page and when
a control does not reach the receiver. The movie needs at least two audio
tracks, a subtitle track and two chapters. It takes the same arguments as
`smoke-cast.py`:

```bash
xvfb-run -a /tmp/castenv/bin/python dev/cast/smoke-cast-osd.py build/src/jellyfin-desktop --url http://127.0.0.1:8096/ --username <user> --events /tmp/cast-events.jsonl
```

With `--namespace-delay 3` the fake receiver lists the launched app for three
seconds before the app reports its `urn:x-cast:com.connectsdk` namespace, and
logs app messages that arrive before then as `dropped early`, as a slow TV
would lose them. The sender should wait, so the log should show none.

The fake receiver checks the sender, not a TV: it does not decode media, and
it fetches only the item. A real receiver also runs a bitrate test, posts its
capabilities, requests `PlaybackInfo`, and streams.

## Checking a file that stops on the TV

When the TV drops back to "Ready to Cast" partway through a film, at about the
same point each time, run `check-stream.sh` on the Jellyfin server against
that file. It reads the file and repeats the server's Chromecast conversion
(copied video, 5.1 AAC to stereo, 6-second fMP4 pieces, as jellyfin-ffmpeg
8.1.3 does it for Server 12.4) into a temporary folder, which it deletes
afterwards. Give it the window in seconds where playback stopped:

```bash
bash check-stream.sh "/path/to/movie.mp4" 300 420
```

It uses `/usr/lib/jellyfin-ffmpeg`. Set `FFMPEG=` and `FFPROBE=` to use other
copies, and `VMAP=0:x AMAP=0:y` if the server log's ffmpeg command maps
streams other than `0:0` and `0:1`. The output has three parts:

1. Audio packets in the window that go back in time or leave a gap. Rounding
   of up to 1.5 ms is only counted.
2. Warnings from the conversion. The occasional `Packet duration: -16 … out of
   range` comes from that rounding and is harmless. `Non-monotonic DTS` or
   errors are not.
3. Converted pieces in the window whose audio has packets without a timestamp
   or going backwards.

The investigation it belongs to is in
[cast-options.md](../../docs/specs/cast-options.md#playback-stops-part-way-through-a-film-open-2026-12-10).
