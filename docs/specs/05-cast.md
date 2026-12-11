# Desktop-to-Chromecast

## CAST-1 — Record the existing behavior

**Needs:** WIN-1, a Windows machine on the receiver's network, and a test Jellyfin account. Use SRV-1 fixtures when the receiver can reach them.

- Record discovery, session start, playback, and stop separately. Start with Server 12.4. When Chrome is available, compare its Cast UI and Jellyfin Web's target list with Desktop. If Chrome is unavailable, use the standalone Windows probe to compare discovery and test the Jellyfin receiver directly. Capture the receiver model, network arrangement, and whether the receiver can reach the server URL. [Probe instructions](https://github.com/AlexStapleton/jellyfin-desktop/tree/codex/cast-probe/dev/cast)
- Use the probe's receiver checks to place the failure. `Jellyfin received no session report from the receiver` means the TV did not complete its bitrate test and capability report, so it most likely could not reach or trust the server address. A new `Chromecast` session without playback means the failure is in item lookup, PlaybackInfo, or the stream. Before `da94ad4`, Desktop's empty target list was expected: Qt WebEngine has no Cast sender, and Desktop now supplies its own. [Reading the receiver checks](../../dev/cast/README.md#reading-the-receiver-checks)
- **Done:** The results distinguish a receiver or network issue, a Jellyfin Web issue, and the missing Desktop sender capability. Link [Desktop #490](https://github.com/jellyfin/jellyfin-desktop/issues/490) or [Web #8241](https://github.com/jellyfin/jellyfin-web/issues/8241) where relevant.

## CAST-2 — Choose an integration through a receiver proof

**Needs:** CAST-1 for hardware validation. Option research can run while that comparison is pending.

See the [integration options and receiver proof](cast-options.md).

**Status (2026-12-10):** Built ahead of the receiver proof, at the owner's request, as a native sender inside Desktop ([design and decisions](cast-options.md#native-sender-in-desktop-implemented)). Discover, start one Jellyfin title, and stop are proven against a fake receiver and a real Jellyfin 12.4 server. The real-receiver proof and the release decision below are still open.

- Review the server Web Cast player and the plugin registration and app features in [nativeshell.js](../../native/nativeshell.js). Compare a supported sender integration, a maintainable native adapter, and opening the Web client in a supported browser as a fallback. Evaluate Windows packaging, licensing and distribution, maintenance, account data handling, and compatibility with the SEC-1 contract.
- Prove discover, start one Jellyfin title, and stop with a real receiver. Check the session ends cleanly. Record which layer owns discovery, playback commands, and session lifecycle.
- **Done:** Record the selected approach or blocker and a review decision on whether Cast is required for the first public release. A UI-only demonstration leaves this task pending.

## CAST-3 — Integrate and validate the selected approach

**Needs:** Accepted CAST-2 proof and, for native integration, the SEC-2 contract.

- Implement device selection, connecting and connected states, playback controls, disconnect and reconnect, and actionable errors. Integrate through the existing playback target experience where the chosen Web and Desktop interfaces allow it. Keep local mpv playback and Jellyfin remote sessions working.
- Advertise Cast capability only when the required sender path is available. If native calls are needed, add only the reviewed methods for the approved page and validate receiver and session lifecycle. Define behavior on account/server switch, network loss, and app exit.
- **Done:** Verify play, pause, seek, stop, reconnect, device removal, and return to local playback on a real receiver. Re-run affected SRV-2 and SEC-2 checks.

**Status (2026-12-10):** Implemented in `da94ad4`: device selection through Web's **Play On** menu, connecting and connected states, playback commands, receiver volume, disconnect with or without stopping the TV app, return to local playback when the receiver is lost, and a toast for receiver errors. The feature is present only when the native `cast` component is. Since 2026-12-11 Desktop also rejoins the session after a lost connection or a restart, and discovery follows RFC 6762 ([details](cast-options.md#native-sender-in-desktop-implemented)). Pending: real-receiver checks of every item above, seek and track changes, reconnect after network loss, and account or server switch during a session. Open issue: on a real Chromecast, one film stops part-way through when started from the beginning; [investigation](cast-options.md#playback-stops-part-way-through-a-film-open-2026-12-10).
