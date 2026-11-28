# Jellyfin Cast probe for Windows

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
as Jellyfin Web does. It never prints the token or message payload.

If playback stalls, run `& '.\Jellyfin Cast Probe.exe' --reference-media`
from PowerShell in the extracted folder. This asks the Default Media Receiver
to play Google's public reference video without contacting Jellyfin or
using your Jellyfin account. Report whether the video plays on the same TV.

To run the source instead, use Python 3.12 and install
`dev/cast/requirements.txt` in a virtual environment. Run
`python dev/cast/probe.py --discover-only` for a discovery-only test or omit the
flag for interactive playback.
