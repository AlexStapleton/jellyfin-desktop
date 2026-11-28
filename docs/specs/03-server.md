# Server compatibility

## SRV-1 — Set up repeatable fixtures

- Prepare isolated Server 12.4 and 10.11.11 test instances, or document equivalent available fixtures. Record server and bundled Web versions, the network topology, and the media inventory. Keep account secrets outside the repo.
- Include a direct-play title, a title that can remux or transcode, selectable audio, external text subtitles, and PGS or VobSub. Add a second client for remote control and SyncPlay. Provide HTTPS and a reverse proxy with a path prefix for connection checks.
- **Done:** Another tester can recreate the fixture or access a documented equivalent. Record any unavailable case without marking it passed.

## SRV-2 — Run the Windows compatibility matrix

**Needs:** WIN-1 and SRV-1. Use the [roadmap matrix](../../ROADMAP.md#3-verify-server-compatibility).

- Verify add server, cancel and retry, sign-in, Quick Connect, and profile reconnect. For a connection failure, follow [find-webclient.js](../../native/find-webclient.js) and [connectivityHelper.js](../../native/connectivityHelper.js) into [SystemComponent.cpp](../../src/system/SystemComponent.cpp), which resolves the URL and requests `/System/Info/Public`.
- Verify direct play, remux, and transcode in the server dashboard, then audio/subtitle selection, resume, remote control, and SyncPlay. Trace Desktop's device profile in [nativeshell.js](../../native/nativeshell.js) and stream options in [mpvVideoPlayer.js](../../native/mpvVideoPlayer.js) and [mpvAudioPlayer.js](../../native/mpvAudioPlayer.js). Check Server 12 library features through the server-supplied Web client.
- For Server 12, add two fixture titles to a collection and a playlist. Open each in Desktop and confirm the media list. In the modern Movies view, apply the Spanish audio and English subtitle filters one at a time. **Playback Baseline** should remain visible and **Playback English Only** should be excluded.
- **Done:** Every row has a result or a specific blocker for each applicable version. The result identifies the artifact tested.

## SRV-3 — Isolate and fix compatibility failures

**Needs:** A failing SRV-2 case.

- Compare the same account, server, and media in Chrome and Desktop. Treat differences in playback method as part of the result. Identify whether the affected behavior belongs to the bundled Web client, Desktop bridge or mpv path, or server.
- For a Desktop defect, preserve compatibility on both supported versions and add focused regression coverage where the failure can run automatically. For Web or Server defects, record the upstream issue and any verified workaround.
- **Done:** Each failure has an owner and reproduction. Re-run affected rows after GPU-2, SEC-2, SEC-3, or CAST-3 changes the relevant path.
