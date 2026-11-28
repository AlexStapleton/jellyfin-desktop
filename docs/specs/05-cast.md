# Desktop-to-Chromecast

## CAST-1 — Record the existing behavior

**Needs:** WIN-1, a Windows machine on the receiver's network, and a test Jellyfin account. Use SRV-1 fixtures when the receiver can reach them.

- Compare Chrome's own Cast UI, the Jellyfin Web target list in Chrome, and the target list in Desktop. Record discovery, session start, playback, and stop separately. Test 12.4 first and repeat on 10.11.11 when available. Capture the receiver model, network arrangement, and whether the receiver can reach the server URL.
- **Done:** The results distinguish a receiver or network issue, a Jellyfin Web issue, and the missing Desktop sender capability. Link [Desktop #490](https://github.com/jellyfin/jellyfin-desktop/issues/490) or [Web #8241](https://github.com/jellyfin/jellyfin-web/issues/8241) where relevant.

## CAST-2 — Choose an integration through a receiver proof

**Needs:** CAST-1 for hardware validation. Option research can run while that comparison is pending.

See the [integration options and receiver proof](cast-options.md).

- Review the server Web Cast player and the plugin registration and app features in [nativeshell.js](../../native/nativeshell.js). Compare a supported sender integration, a maintainable native adapter, and opening the Web client in a supported browser as a fallback. Evaluate Windows packaging, licensing and distribution, maintenance, account data handling, and compatibility with the SEC-1 contract.
- Prove discover, start one Jellyfin title, and stop with a real receiver. Check the session ends cleanly. Record which layer owns discovery, playback commands, and session lifecycle.
- **Done:** Record the selected approach or blocker and a review decision on whether Cast is required for the first public release. A UI-only demonstration leaves this task pending.

## CAST-3 — Integrate and validate the selected approach

**Needs:** Accepted CAST-2 proof and, for native integration, the SEC-2 contract.

- Implement device selection, connecting and connected states, playback controls, disconnect and reconnect, and actionable errors. Integrate through the existing playback target experience where the chosen Web and Desktop interfaces allow it. Keep local mpv playback and Jellyfin remote sessions working.
- Advertise Cast capability only when the required sender path is available. If native calls are needed, add only the reviewed methods for the approved page and validate receiver and session lifecycle. Define behavior on account/server switch, network loss, and app exit.
- **Done:** Verify play, pause, seek, stop, reconnect, device removal, and return to local playback on a real receiver. Re-run affected SRV-2 and SEC-2 checks.
