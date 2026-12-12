# Jellyfin Desktop fork roadmap

The first Windows preview should have a repeatable build, verified playback on Windows 11, and a documented Windows compatibility baseline for Jellyfin Server 12.4. Security hardening and Desktop-to-Chromecast are separate workstreams. Review the Cast proof of concept before committing to a release date for that feature.

Use this file as a progress tracker. Check an item when its result is verified. Record partial results or blockers under the item and link the build, issue, or PR when available. For a hardware-dependent check, record the machine, driver, app build, server version, and relevant settings.

The [implementation specs](docs/specs/README.md) define task IDs, code entry points, prerequisites, and acceptance checks. Include the task ID when recording progress or opening a related PR.

## Current state (2026-12-10)

**Working branch:** fork `master` holds all fork work (last fast-forwarded on 2026-12-11). Start new work from it. It combines `codex/windows-combined` (packaging, bridge, artwork, connection retry, and mpvqt shutdown changes), `codex/cast-probe` (the standalone Cast probe), and upstream `master` at [`1539cc8`](https://github.com/jellyfin/jellyfin-desktop/commit/1539cc8). The upstream merge had no conflicts. The individual `codex/*` branches were merged in full and are being removed (2026-12-11); their last commits remain in `master`'s history.

**Verified on the working branch:** Linux build with Qt 6.9.3 and the pinned mpvqt submodule, no compiler warnings, all five CTest targets (37 checks in `test_systemcomponent`, 27 in `test_cast`), and the connection screen rendering under Xvfb. Ubuntu 24.04's packaged Qt 6.4 cannot build the pinned mpvqt 1.2.1, so the cloud build installs Qt 6.9.3 with aqtinstall to match the Windows pin. Windows CI also runs on `claude/**` branches of the fork.

**Since the fork point, upstream added:** mpvqt 1.2.1 (upstream PR #1313, the same pin as the fork's shutdown candidate), cleaner signal disconnection in `mpvVideoPlayer.js`, Windows pointer-device reporting to the page, and a Qt ≥ 6.11 dropdown popup fix. None of these touch the fork's bridge changes. The WebEngine `ControlsDelegates` packaging fix is still fork-only.

**Chromecast in Desktop (`da94ad4`):** Desktop now has its own Cast sender. Receivers on the network appear in Jellyfin Web's **Play On** menu as `<TV name> - Chromecast`, and casting uses the official Jellyfin receiver, as Jellyfin Web in Chrome does. Verified on Linux with unit tests and an end-to-end run against a fake receiver and Jellyfin 12.4. The owner cast to Loft TV with release `v2.1.0-pre2-fork.1` on Windows; playback and Disconnect worked. [Design and validation](docs/specs/cast-options.md#native-sender-in-desktop-implemented)

**Next actions:**

1. **CAST-3:** In a Windows build that includes `da94ad4`, open **Play On**, allow the firewall prompt, pick Den TV, and play the same movie. If the TV stays on **Ready to Cast**, that is the receiver-to-server problem the probe diagnoses; continue with step 2.
2. **CAST-1:** Run the updated Cast probe on the Windows PC against Den TV. Its new receiver checks show whether the TV completed its first requests to Jellyfin, and whether the server address and certificate are usable by a receiver. See [section 5](#5-prove-desktop-to-chromecast-on-a-real-receiver).
3. **WIN-2/WIN-3/SRV-2:** Test the working branch's Windows ZIP against Server 12.4 using the [portable check](docs/specs/01-windows.md#run-the-portable-windows-check) and the [compatibility matrix](#3-verify-server-compatibility).
4. **SEC-2:** Implement the origin policy for the native bridge.

## Start here

1. **[WIN-1](docs/specs/01-windows.md#win-1--produce-a-reproducible-x64-test-artifact)** is the first implementation task. Build the current revision on a Windows runner using the existing workflow and record the run, exact commit, dependency pins, and retrievable `windows-x64-portable` archive. If hosted CI is unavailable, use the documented local Windows build and record the same details.
2. **[SRV-1](docs/specs/03-server.md#srv-1--set-up-repeatable-fixtures)** and **[SEC-1](docs/specs/04-security.md#sec-1--document-the-bridge-contract)** can start while the Windows artifact is being built. Set up the server fixtures and inventory the native bridge.
3. Once the ZIP is available, use it for **WIN-2/WIN-3** package checks, **GPU-1** on the same Radeon 780M PC and title, and **SRV-2** against Server 12.4. Use **CAST-1** when the Windows PC and receiver are available on the same network.

The first milestone is a Windows build with recorded packaging, playback, and server compatibility results. Decide whether Cast belongs in the preview independently of the baseline. A deferred decision keeps Cast work open without holding the Windows build.

## Starting point

- [x] Identify the starting revision as `7093013` (Jellyfin Desktop 2.1.0-pre2).
- [x] Build on Linux, pass all four existing CTest targets, and verify that the connection screen renders.
- [x] Confirm the reported workaround on Windows 11. Jellyfin Media Player 1.12.0 crashed in `libmpv-2.dll` on a Radeon 780M while playing from Server 12.4. The same title worked after hardware decoding was disabled.
- [x] Merge upstream `master` at `1539cc8` (2026-12-09) into the working branch. Rebuild and re-run CTest on Linux.

## 1. Establish a Windows baseline

- [x] Build 2.1.0-pre2 with the versions pinned in Windows CI and produce a portable test package. Record the commit, architecture, Qt version, and mpv version.
- [x] Align the Windows setup documentation with the Qt version pinned in CI.
- [ ] Test launch, server connection, playback, and clean exit on Windows 11. Check that the app process exits after closing the window.
- [ ] Check the packaged WebEngine tooltips and JavaScript dialogs. Apply the deployment fix if the package is missing the runtime QML delegates, then verify the rebuilt package. [Upstream issue #1319](https://github.com/jellyfin/jellyfin-desktop/issues/1319) · [PR #1321](https://github.com/jellyfin/jellyfin-desktop/pull/1321)

**WIN-1 status:** The fix branch produced a Windows x64 portable artifact. Windows source pins are Qt 6.9.3, mpv `20261108-git-55d3feb45c`, and mpvqt `2ebbd38bf65d01be9c55d673ecd43c8bb9a6fc8e`. The [official upstream portable asset](https://github.com/jellyfin/jellyfin-desktop/releases/download/v2.1.0-pre2/jellyfin-desktop-v2.1.0-pre2-windows-x64-portable.zip) at baseline revision `7093013` remains useful for comparisons. Its outer ZIP matched GitHub's published SHA-256 `17d83a6b035bd28a87e0961a78bc02abd6335b21a8e66511bcfdad9cfc785b85`.

**WIN-2 status:** The upstream ZIP lacked `qml/QtWebEngine/ControlsDelegates`. The shared Windows deployment step now copies the module, and Windows CI confirms the files are in the package. The dialog smoke test on Windows is pending.

**Build provenance:** The user confirmed the extracted pre2 package on Windows lacked `ToolTip.qml`. Use a fork CI artifact to check the deployment fix. The fork's public `master` points to the baseline revision.

**Baseline CI run:** [Run 46084861206](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46084861206) succeeded and published `windows-x64-portable` from `master` at `7093013`.

**Fix branch CI run:** [Run 46086259113](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46086259113) succeeded at `e0a4cdfd073c6e1b47bec40b3817147775b99509` and published `windows-x64-portable` (artifact 15239775530, published SHA-256 `850656d25a106d555e368981ef2a301159b0318abf5707700aec36f3ed50a41c`).

**CI verification:** Commit `cfa32b2` adds Windows CTest, a portable ZIP contents check, and a push trigger for the fork's `codex/windows-*` branches (that trigger was removed on 2026-12-11 with the branches). [Verification run 46087446979](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46087446979) passed, including the archive check for `ControlsDelegates/qmldir` and `ToolTip.qml`. Rendering the dialogs on Windows still needs verification.

**Combined preview:** `dc9d5f9` combines the packaging, bridge, and artwork changes. Linux CTest passed. The preview signed in, played a title with a text subtitle, loaded native artwork, handled remote playback commands, and exited cleanly on both fixture servers. [Windows preview run 46107493498](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46107493498) passed Windows CTest and ZIP checks, and published `windows-x64-portable` (artifact 15247863704, published SHA-256 `54989103f98fc3e343e20fa959610cd8b9554e9eb9da36275796aa70399ea300`).

**Integrated Windows build:** `b920414` brings together the packaging, bridge, artwork, connection retry, and mpvqt shutdown changes. Windows CTest and portable ZIP checks passed. This is the build used for the reported Radeon retest. [Windows run 46117854382](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46117854382)

## 2. Verify the Radeon 780M playback case

**GPU-1 baseline result:** The user reported successful playback with the official Windows x64 2.1.0-pre2 portable build on the Radeon 780M after the 1.12.0 crash. The playback overlay confirms active `d3d11va-copy` hardware decoding of H.264 at 1920×800 and 23.976 fps. The reported crash did not recur in this run. Keep this as a Windows regression case and leave GPU-2 inactive unless the crash recurs. A separate **Disabled** comparison on pre2 is still open.

- [x] Replay the original title and close the integrated Windows build on the same Radeon PC. The user reported successful playback and clean exit.
- [ ] Record the active decoder and compare **Copy** and **Disabled** if needed for further diagnosis.
- [ ] Record the GPU driver, video codec and profile, subtitle format, server playback method, and client log around playback start.
- [ ] If the fork crashes in **Copy** mode, keep **Disabled** as the local workaround and verify a targeted fix on the affected PC before considering a wider default change. If both modes work, keep the comparison in the Windows regression checklist.

## 3. Verify server compatibility

**SRV-1:** The [compatibility lab](dev/compat/README.md) starts both versions with a separate data directory per version and a TLS reverse proxy on loopback. Verified cold-start readiness, version and Web lookups over HTTPS, API sign-in, and indexing of generated titles on both versions. The fixtures include two audio tracks, external SRT, and an optional generated VobSub sample. SyncPlay requires a second interactive client.

**Linux smoke, separate from the Windows matrix:** The Desktop harness verified HTTPS navigation across both path prefixes, cancel and retry, password and Quick Connect sign-in, advancing mpv playback with server-reported Direct Play and Transcode, alternate audio, and selection of text and graphical subtitle streams. A second session remotely paused, resumed, sought, and stopped playback, and the server saved the resume position on both versions. Relaunching the preview with the same profile restored the server connection and sign-in on both versions. Linux processes exited cleanly. A bitmap subtitle was visible in the headless Linux capture. The video area was black on both the baseline and candidate, so visual video rendering remains open.

**Remux check:** Both fixture servers remuxed the baseline title with video and audio copied when **Always force transcode** was enabled in Desktop. The Web session reported `Transcode` for this HLS stream. The server stream-copy flags and `FFmpeg.Remux` logs confirmed both streams were copied.

**Server 12 library check:** The preview displayed a fixture collection and playlist, including their media entries, in the embedded Web client. The modern Movies view applied the Spanish audio and English subtitle filters independently. Both filters kept **Playback Baseline** visible and excluded **Playback English Only**. Clearing each filter restored both titles.

**SyncPlay check:** Two Desktop instances played in sync and paused and resumed together on Server 10.11.11. The Linux lab could sign in to Server 12.4 from either profile individually and could restore a saved sign-in. It did not establish two simultaneously signed-in sessions for the SyncPlay test. Group reconnect still needs testing.

**SRV-3 connection retry:** [`7d09a61`](https://github.com/AlexStapleton/jellyfin-desktop/commit/7d09a61) keeps a cancelled connection attempt from resetting or navigating over a new attempt. Four controlled checks covered cancelled success and failure followed by retrying the same or a different address. Linux CTest passed, and the client successfully connected and played through both fixture prefixes after an immediate retry. [Windows build 46108474443](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46108474443) passed and published a separate portable ZIP for this follow-up.

**SRV-3 artwork fix:** [`bdce3ff`](https://github.com/AlexStapleton/jellyfin-desktop/commit/bdce3ff) keeps the Jellyfin base path in native artwork requests and Windows media-control thumbnails. Before the fix, the proxy logged 404s for image paths missing the prefix. The Linux client loaded artwork successfully through both prefixes after the fix. [Windows build 46106922818](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46106922818) passed CTest and portable package checks and published a ZIP.

Run these checks with the packaged Windows client against Server **12.4**. Windows testing against Server **10.11.11** is deferred because the user has no older instance available. The recorded Linux results still apply. If a flow fails, compare it in Chrome against the same server to help locate the problem. [Server 12.0 release notes](https://github.com/jellyfin/jellyfin/releases/tag/v12.0)

| Check | 12.4 | 10.11.11 |
| --- | --- | --- |
| Add server and sign in over HTTPS, including a reverse proxy with a URL path prefix | Pending | Deferred |
| Quick Connect with the server's bundled Web client | Pending | Deferred |
| Direct Play, Remux, and Transcode confirmed in the server dashboard | Pending | Deferred |
| Audio and subtitle track switching, external text subtitles, and PGS or VobSub | Pending | Deferred |
| Resume position, playback reporting, and remote control from another Jellyfin client | Pending | Deferred |
| SyncPlay pause, resume, and reconnect | Pending | Deferred |
| Server 12 library collections, playlists, and language filters in the embedded Web UI | Pending | — |

- [ ] Record any failure with the client and server versions, steps to reproduce, expected and actual behavior, and a link to the relevant Desktop, Web, or Server issue.

## 4. Harden the web-to-native boundary

- [x] Inventory the native methods required by the bundled connection screen, server Web client, settings, and mpv playback. [Bridge inventory and proposed capability policy](docs/specs/bridge-inventory.md)
- [ ] Keep local script launching on the native input path and verify existing shortcuts still work.
- [ ] Limit native bridge access to the bundled connection screen and selected server. Verify that unrelated pages cannot reach native controls and that sign-in, settings, and playback still work.
- [ ] Review the mixed-content defaults and evaluate per-server CA trust. Verify standard HTTPS and private-CA connections with certificate verification enabled. [Certificate PR #1254](https://github.com/jellyfin/jellyfin-desktop/pull/1254)

**SEC-2 input slice:** [`3e92df9`](https://github.com/AlexStapleton/jellyfin-desktop/commit/3e92df9) removes script and crash method publication and replaces the Web host-command dispatcher with explicit fullscreen control. Linux tests and GUI smoke passed on both server versions, including a configured native keyboard shortcut and toggling fullscreen. [Windows run 46088741752](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46088741752) passed. The broader origin and capability policy is still pending.

**SEC-2 bridge cleanup:** [`de05ae1`](https://github.com/AlexStapleton/jellyfin-desktop/commit/de05ae1) removes the unused page-fetch method and its QML navigation handler. Linux CTest and HTTPS Quick Connect and transcoded playback passed on both fixture servers with a Content Security Policy header. [Windows build 46107069913](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46107069913) passed and published a portable ZIP.

**SEC-2 native component exports:** [`ba5fc0b`](https://github.com/AlexStapleton/jellyfin-desktop/commit/ba5fc0b) limits display, power, and taskbar to native callers. Linux CTest passed, and the live client verified that player, settings, and playback still worked on both server versions. [Windows build 46107842918](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46107842918) passed and published a portable ZIP for this follow-up.

## 5. Prove Desktop-to-Chromecast on a real receiver

**CAST-1 partial result:** The combined Windows build showed **No cast targets available**. The standalone probe on the same PC discovered Den TV, connected, signed in to Jellyfin, found the chosen movie, and launched the Jellyfin receiver. The TV showed **Ready to Cast** and the movie did not start. Playback and stop still need verification. [Probe instructions](https://github.com/AlexStapleton/jellyfin-desktop/tree/master/dev/cast)

**CAST probe follow-up:** `c4c56ad` added Jellyfin Web's Identify command and a socket write result. The later wire comparison found an extra layer of JSON quoting in this revision. [Windows probe build](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46122198147)

**CAST probe retest:** Den TV stayed on **Ready to Cast**. The probe wrote `Identify` and `PlayNow` and timed out waiting for `playbackstart`. The `bf15ca6` diagnostic build checks the server's CORS preflights for the official Jellyfin receiver origin, reports standard Cast media state on failure, and can load Google's public sample on the Default Media Receiver. The real receiver and server checks remain open. [Diagnostic build](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46122719922) · [Google Cast reference sender](https://github.com/googlecast/CastVideos-chrome)

**CAST wire review:** `fb20830` restores a single JSON document on the wire and tests the encoded Cast frame. The original probe also used one JSON document and stalled, so the extra quoting cannot explain the original failure. The stable receiver fetches the item's metadata from Jellyfin before it shows **Loading** and can fail at that step without sending an error to the probe. [Failure analysis](docs/specs/cast-options.md#ready-to-cast-with-no-playback) · [Probe build](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46167389967)

**Why Desktop listed no targets (before `da94ad4`):** Jellyfin Web's Cast player needs `window.chrome.cast`, which only Google Chrome's Media Router provides. Qt WebEngine has no Cast sender, so **No cast targets available** was expected in every Desktop build before `da94ad4`. It does not indicate a network fault. This is why Desktop now has its own sender.

**CAST receiver diagnosis (2026-12-10):** Traced the stable receiver v1.3.2 (app ID `F007D354`, the server default named **Stable**). For a movie, the receiver starts two server paths concurrently: a bitrate test followed by a capability report (`POST /Sessions/Capabilities/Full`), and the item request (`GET /Items/<id>`). Only after the item request does it set **Loading** and request `PlaybackInfo`. The item request has no error handler, so a receiver that cannot reach or trust the server stays on **Ready to Cast** and reports nothing. The PC-side probe succeeds in that case because the PC can use addresses and certificates the TV cannot: VPN and `.local` addresses, private CAs installed in Windows, or intermediate certificates Windows has cached in its certificate store. Jellyfin explicitly allows a receiver to reuse the sender's token (`AuthorizationContext` exempts `Chromecast` clients from token updates), so a mismatch between the receiver's and the sender's device IDs is not the cause.

**CAST probe update:** [`4569c6e`](https://github.com/AlexStapleton/jellyfin-desktop/commit/4569c6e) adds three checks. (1) After the PlayNow timeout, it compares this account's Jellyfin sessions with the list taken before `Identify`. A new or updated `Chromecast` session proves the TV completed its bitrate test and capability report. Jellyfin creates sessions only from capability and playback reports, so the check cannot see the item request itself. (2) It classifies the server address as loopback, CGNAT/Tailscale, link-local, `.local`, private, or public, without printing it. (3) It validates HTTPS against Mozilla's public CA bundle only, the way a receiver does. Verified against Jellyfin 12.4 in Docker with a non-admin account. The session check returned the correct result in all four cases, including a stale receiver session from an earlier run. The certificate check gave the correct verdict in real TLS handshakes for a complete chain, a missing intermediate, a self-signed certificate, a host name mismatch, and an expired certificate. Probe unit tests: 18 passed. [Probe instructions](dev/cast/README.md#reading-the-receiver-checks)

**Next CAST-1 step for the user:** Download `jellyfin-cast-probe-windows` from the working branch's latest **Cast probe for Windows** run. Run it with the same server address used before and choose the same movie. Report the `Server address check`, `Receiver certificate check`, and final Jellyfin session lines. If Jellyfin received no session report from the receiver, run it again with the server's LAN `http://` address. Then run `--reference-media` once to confirm the TV plays Google's sample.

**Native sender (2026-12-10):** [`da94ad4`](https://github.com/AlexStapleton/jellyfin-desktop/commit/da94ad4) adds the sender described under the Windows-native adapter option, built before the receiver proof at the owner's request. Native code discovers receivers with mDNS, runs the Cast channel, and launches the Jellyfin receiver; a new Web player plugin speaks the Jellyfin receiver protocol and lists each receiver under **Play On**. It needs no new dependency. `test_cast` (27 checks) and the [`smoke-cast.py`](dev/cast/smoke-cast.py) end-to-end run pass on Linux. The end-to-end run cast a movie to [a fake receiver](dev/cast/fake_receiver.py) that fetched it from Jellyfin 12.4 with the relayed token, followed progress, paused, and ended the session from **Disconnect**. Real receivers can still stall at **Ready to Cast** for the receiver-side reasons above. [Design, decisions, and open checks](docs/specs/cast-options.md#native-sender-in-desktop-implemented)

**CAST-2 research:** [Integration options](docs/specs/cast-options.md) cover the Chrome baseline, supported sender and native adapter options, and the receiver proof needed for a decision.

- [x] Verify that the standalone Windows probe discovers the target Desktop missed.
- [x] Verify the probe connects and launches the Jellyfin receiver.
- [x] Locate the receiver step that can stall silently and add probe checks that distinguish an unreachable or untrusted server from a later playback failure.
- [ ] Run the updated probe on Den TV and record which side of that boundary the failure is on.
- [ ] Verify Jellyfin playback and stop against Server 12.4. Compare against Jellyfin Web in Chrome when available. [Desktop request #490](https://github.com/jellyfin/jellyfin-desktop/issues/490) · [Jellyfin Web report #8241](https://github.com/jellyfin/jellyfin-web/issues/8241)
- [x] Evaluate Windows-compatible Cast integrations and document the dependency and licensing implications. Chosen: a native sender using Qt Network only, no new dependency (`da94ad4`).
- [x] Prove discovery, play, and stop against a fake receiver and a real Jellyfin 12.4 server.
- [x] Prove discovery, play, and stop with one real receiver and a Jellyfin title. Loft TV, release `v2.1.0-pre2-fork.1` on Windows (2026-12-10).
- [ ] Review the proof of concept and decide whether Cast belongs in the first public release or a later release.
- [x] Add device selection, playback controls, disconnect, and error messages (`da94ad4`).
- [ ] Verify the flow on a real receiver, including seek, track changes, reconnect after network loss, and account or server switch.

## 6. Release and maintain the fork

**WIN-3 / REL-1 shutdown failure:** On the official 2.1.0-pre2 Windows x64 portable build, playback worked with `d3d11va-copy` on the Radeon 780M, but closing the player briefly froze the PC and produced Event ID 1000 at 3:39:25 p.m. Pacific on 2026-11-27. Windows reported `0xc0000005` in AMD's OpenGL driver `atio6axx.dll` version `32.0.31041.1004`, offset `0xB1F4E1`. The root cause is undetermined. Clean shutdown failed for this run. Track this separately from the 1.12.0 playback-start fault and from upstream #1352 unless further evidence connects them.

**REL-1 shutdown candidate:** [`c5f738c`](https://github.com/AlexStapleton/jellyfin-desktop/commit/c5f738c) updates the Windows test branch to mpvqt 1.2.1 as proposed in [upstream #1313](https://github.com/jellyfin/jellyfin-desktop/pull/1313). The prior pin frees the OpenGL context in the QML item destructor. The update frees it in the renderer destructor. The static Linux build passed all four tests and played and exited successfully during active playback on both server versions. [Windows run 46088268058](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46088268058) passed and published the candidate ZIP. The user retested the integrated build `b920414` on the Radeon 780M with the original title and reported no issue closing the program. This passes the reported shutdown case. Decoder telemetry was not provided for this run.

**REL-1 upstream status:** Upstream merged the same mpvqt 1.2.1 update as upstream PR #1313 on 2026-11-30. The working branch pins mpvqt `8a4d1ae` (v1.2.1), as upstream does, so the fork no longer carries its own dependency change for the shutdown fix. `codex/windows-mpvqt-teardown` is superseded. Its `mpvrenderer-wrapper.cpp` compatibility macro for older Qt headers remains in the fork.

- [ ] Triage Windows shutdown and large-library memory usage on the preview build. Record which issues reproduce and prioritize fixes based on impact. [Shutdown #1352](https://github.com/jellyfin/jellyfin-desktop/issues/1352) · [Memory #1359](https://github.com/jellyfin/jellyfin-desktop/issues/1359)
- [ ] Automate repeatable checks where practical. Keep manual checks for Windows packaging, the Radeon playback case, and receiver testing.
- [x] Automate publishing: [release-windows.yml](.github/workflows/release-windows.yml) builds, tests, and publishes a Windows release from the Actions tab. [How to release](docs/releases/README.md)
- [x] Publish test build `v2.1.0-pre2-fork.1` (pre-release) and record the Windows install result. Installed on Windows and cast to Loft TV (see the progress log). `v2.1.0-pre2-fork.2` followed from `aefedf8`.
- [ ] Publish `v2.1.0-pre2-fork.3` with the review fixes: run **Release Windows build** from `master` with that tag. [Notes](docs/releases/v2.1.0-pre2-fork.3.md)
- [ ] Review the Windows baseline and server compatibility results before publishing a preview. Include a changelog, exact build revision, tested server versions, and known limitations.
- [ ] Run the same checks when updating from upstream, changing Qt or mpv, or adding support for a new server version.

## Progress log

| Date | Result | Evidence or next action |
| --- | --- | --- |
| 2026-11-27 | Linux baseline passed | Build, four CTest targets, and the connection screen were verified in the cloud workspace. |
| 2026-11-27 | Old Windows client playback workaround confirmed | Disabling hardware decoding restored playback. Repeat with the current fork on the same GPU and title. |
| 2026-11-27 | Windows 2.1.0-pre2 playback succeeded with hardware decoding | User's overlay showed `d3d11va-copy` for H.264. Keep the case for future Windows builds. |
| 2026-11-27 | Windows 2.1.0-pre2 exit crashed after playback | Event Viewer identified the AMD OpenGL driver. Compare exiting after stopping playback with the original close, and collect the client log if it recurs. |
| 2026-11-27 | Windows preview and separate shutdown candidate published | Both Actions runs passed Windows CTest and portable package checks. |
| 2026-11-27 | Preview exercised on Server 10.11.11 and 12.4 | Linux checks covered playback modes, remote control, reconnect, and artwork. Server 12 collection, playlist, and language filters passed. |
| 2026-11-28 | Integrated Windows build `b920414` passed the Radeon retest | User reported the original title played and the app closed cleanly on the Radeon 780M. Decoder telemetry not recorded. [Run 46117854382](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/46117854382) |
| 2026-11-28 | Desktop showed no Cast targets. The probe discovered Den TV and launched the receiver | TV stayed on **Ready to Cast**. The probe timed out waiting for `playbackstart`. The `fb20830` probe build was not run on the TV. |
| 2026-12-10 | Fork work and upstream `1539cc8` merged on `claude/sleepy-bardeen-yxb1o7` | No conflicts. Linux build with Qt 6.9.3 had no warnings, 4/4 CTest passed, and the connection screen rendered. |
| 2026-12-10 | Working branch fast-forwarded into fork `master` at `6aa261b` | [Windows run 48606786952](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/48606786952) passed Windows CTest and the package check, and published `windows-x64-installer`, `windows-x64-portable`, and the Cast probe ([run 48606786960](https://github.com/AlexStapleton/jellyfin-desktop/actions/runs/48606786960)). The portable ZIP contents were checked. The installer could not be run or unpacked in the cloud lab, where Wine fails to start. A GitHub release could not be created from the cloud session. Draft notes: [docs/releases/v2.1.0-pre2-fork.1.md](docs/releases/v2.1.0-pre2-fork.1.md). |
| 2026-12-10 | Release workflow added | **Release Windows build** rebuilds and tests the Windows app and Cast probe, then publishes a GitHub release with checksums. The publish step was dry-run here with the real installer, ZIP, and probe, and correctly refused when a file was missing. Next: the owner runs it from the Actions tab with tag `v2.1.0-pre2-fork.1`. [How to release](docs/releases/README.md) |
| 2026-12-10 | Cast stall traced to the receiver's silent item lookup | Probe `4569c6e` reports whether the TV reached Jellyfin, whether the address and certificate suit a receiver, and the receiver channel. Verified against Jellyfin 12.4 and local TLS cases. Next: user runs it on Den TV. |
| 2026-12-10 | Native Chromecast sender added in `da94ad4` | Linux: 5/5 CTest targets including `test_cast` (27 checks), and `smoke-cast.py` cast from the real app to a fake receiver against Jellyfin 12.4. Next: try it on Den TV from a Windows build. |
| 2026-12-10 | First real cast from Desktop | User installed release `v2.1.0-pre2-fork.1` (`9c63334`) on Windows, cast to Loft TV, and playback worked. The active-player menu showed Display mirroring, Set as default, Remote Control, and Disconnect. Disconnect returned the TV to its idle Chromecast screen. Not yet recorded: seek, track changes, network loss, Den TV. |
| 2026-12-11 | Release `v2.1.0-pre2-fork.2` published by the owner | Built from `aefedf8`. Installer, portable ZIP, Cast probe and checksums attached; the Windows, macOS and AppImage builds of that commit passed. |
| 2026-12-11 | Full code review, then fixes | [Review and fix status](docs/reviews/2026-12-11-full-review.md): 6 of 7 security items (the Linux AppImage sandbox is left), 23 of 24 everyday bugs, all 9 Chromecast items, and most build and release items fixed; what was left is listed with reasons. The Windows taskbar integration, empty since the Qt 6 port, is implemented. Linux: no warnings, 5/5 CTest (53, 52 and 28 checks in the main suites). Windows-only code is checked by the Windows CI build. Next: the owner releases `v2.1.0-pre2-fork.3` and tries the taskbar buttons. |
| 2026-12-11 | Review leftovers fixed | Second round on the review's left-over items, at the owner's request: the MpvQt node leak (LeakSanitizer: 197 KB per 1000 command rounds before, none after), held buttons repeating toggles, stale MPRIS and macOS artwork, MPRIS rate and position, fewer player updates to the page, the AppImage web sandbox (tested with seccomp active in the renderer), a checksum-pinned Inno Setup, and Debian packaging (built and installed in Debian trixie containers). Linux: 6/6 CTest. Details in the [review](docs/reviews/2026-12-11-full-review.md#fix-status-2026-12-11). |
| 2026-12-11 | `v2.1.0-pre2-fork.3` published by the owner; fork.4 notes | fork.3 was built from `13bc05f` (first round of review fixes). The second round is released as `v2.1.0-pre2-fork.4` from `master`, with [its notes](docs/releases/v2.1.0-pre2-fork.4.md); the fork.3 notes were put back to what was published, and the Debian version is now `2.1.0~pre2+fork4-1`. |
| 2026-12-11 | Release `v2.1.0-pre2-fork.4` published | Built from `1b84350` by Release Windows build run #6, started from this session at the owner's request. Installer, portable ZIP, Cast probe and checksums attached. The test, Windows and AppImage builds of that commit passed; the macOS build was cancelled again because GitHub had no Mac runner free, so the macOS media-key change is still not compiled. |
| 2026-12-11 | Connecting fixed (fork.5) | The owner reported that fork.4 stays on "Connecting to …" and opens the server in the browser. Cause: the fork.3 link check (review S4) also caught the start page's scripted move to the server, because Chromium reports `window.location` as a clicked link. Bundled pages are now exempt. Reproduced and checked in the real app against a fake server; the review's S4 row is corrected. Notes: [fork.5](docs/releases/v2.1.0-pre2-fork.5.md). |
| 2026-12-11 | Release `v2.1.0-pre2-fork.5` published | Built from `93869c3` by Release Windows build run #7, started from this session with the owner's approval. Installer, portable ZIP, Cast probe and checksums attached. The test, Windows and AppImage builds of that commit passed; the macOS build was still waiting for a GitHub Mac runner. |
| 2026-12-11 | Second review and fixes | [Second review](docs/reviews/2026-12-11-second-review.md): 39 items across startup, playback, platform, Chromecast and build, including regressions from the first round (Reset Saved Server, SSO return, `--tv`, CEC retry loop) and a bypass of the custom mpv option filter (now an allow-list, the owner's choice). All fixed. New end-to-end smoke test (connect, SSO return, Reset Saved Server) runs the app under Xvfb in the Linux test job. Windows package about 12 MB smaller. Linux: no warnings, 7/7 CTest. |
| 2026-12-11 | Version 2.2.0 | The owner chose to release the fork as `v2.2.0` (a full release, no suffix): `VERSION` is now `2.2.0`, the release workflow accepts a tag without a suffix, Debian `2.2.0-1`. Notes: [v2.2.0](docs/releases/v2.2.0.md). See [docs/releases/README.md](docs/releases/README.md#version-numbers) for what this means next to upstream's version numbers. |
| 2026-12-11 | Release `v2.2.0` published | Built from `2b7d73c` by Release Windows build run #8, started from this session with the owner's approval; a full release, shown as the latest. Installer 188 MB (fork.5: 200 MB), portable ZIP 243 MB (fork.5: 254 MB), Cast probe and checksums attached. |
| 2026-12-11 | Cast: title and control after rejoining | The owner reported that after installing v2.2.0 during a cast, the app showed the TV as playing with no title and no control. Cause: the Jellyfin receiver answers `Identify` with a `playbackstop` carrying its current item, which the player took as a real stop (fork.5 too). Now read as the receiver's state, with a `playbackstart` for Web. New Node test `test_cast_player_js` (fails 5 of 6 on v2.2.0). See [cast-options.md](docs/specs/cast-options.md). |
| 2026-12-11 | Version 2.2.1 | The owner approved a v2.2.1 release with the rejoin fix: `VERSION` 2.2.1, Debian `2.2.1-1`. Notes: [v2.2.1](docs/releases/v2.2.1.md). |
| 2026-12-11 | Release `v2.2.1` published | Built from `0c2d6ec` by Release Windows build run #9, started with the owner's approval; a full release, now the latest. Installer 188 MB, portable ZIP 243 MB, Cast probe and checksums attached. |
| 2026-12-11 | Update check you can see, and self-update | The owner could not find the update check (it was only a startup pop-up shown when a newer release exists). New: **Client Settings → Updates** with the version and **Check for updates**; on an installed Windows copy, **Download and install** downloads the newest installer, checks it against the release's `SHA256SUMS.txt`, asks in a native dialog, installs silently into the same folder and mode, and restarts the app (the owner chose self-update). Elsewhere the button opens the release page. New `test_updater` (22 checks, local HTTP server), smoke scenario `updates`, and a Windows CI step that runs the silent upgrade. See [docs/releases/README.md](docs/releases/README.md#update-check-and-self-update). |
| 2026-12-11 | Version 2.3.0 | The owner approved releasing the Updates section and self-update as `v2.3.0`: `VERSION` 2.3.0, Debian `2.3.0-1`. Notes: [v2.3.0](docs/releases/v2.3.0.md). |
| 2026-12-11 | Release `v2.3.0` published | Built from `05bf89e` by Release Windows build run #10, started with the owner's approval; a full release, now the latest. Installer 188 MB, portable ZIP 243 MB, Cast probe and checksums attached. The first branch build hung in the new silent-upgrade check (`Start-Process -Wait` also waited for the relaunched app) and was cancelled; the check now waits for the installer process alone, with limits, and passed in both the branch build and the release build. |
| 2026-12-12 | Cast: offer to resume after the TV stops by itself | The owner asked to fix the two big cast problems (4K/HDR fails to start; some films stop part-way). Both start on the server, whose Jellyfin is installed directly on Linux; the owner will run read-only checks there and paste the output (the failed `tonemap_cuda` job's `FFmpeg.Transcode-*.log`, `nvidia-smi` and the CUDA filters as the `jellyfin` user, and `dev/cast/check-stream.sh` on Black Panther 5:00–7:30). Meanwhile, the owner chose an app-side workaround: when the TV stops a video part-way through, Desktop asks whether to start it again 10 s earlier. Decisions and tests: [cast-options.md](docs/specs/cast-options.md#playback-stops-part-way-through-a-film-open-2026-12-10). CMake now configures again when `VERSION` changes (a stale build directory had kept reporting 2.2.1). Linux: 9/9 suites, cast player JS test 13/13. |
| 2026-12-12 | 4K/HDR casting fixed on the server | 1917 plays on Loft TV again. Cause: an `apt autoremove -y` on 2026-11-25 had removed the server's NVIDIA driver (installed as automatic dependencies by an unattended upgrade), so every video conversion failed with `CUDA_ERROR_NO_DEVICE`. The owner reinstalled `nvidia-driver-580-server` (last series for the GTX 1060; now marked manual) and started `nvidia-persistenced` (idle P0 28 W → P8). Details: [cast-options.md](docs/specs/cast-options.md#which-files-fail-to-cast-and-why-2026-12-11). |
