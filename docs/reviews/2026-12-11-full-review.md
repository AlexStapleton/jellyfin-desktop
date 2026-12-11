# Full code review, 2026-12-11

Reviewed commit: `aefedf8` (master, the source of release v2.1.0-pre2-fork.2).

## How the review was done

- Five independent reviewers each read one area line by line:
  1. playback (`src/player`, the mpv JS players)
  2. Chromecast (`src/cast`, `desktopCastPlayer.js`, cast tests)
  3. core, UI, settings and the web bridge
  4. platform integration (input, display, power, taskbar, MPRIS)
  5. build, CI and packaging
- Each reviewer reported only what it had traced end to end. Items it could not fully prove are marked *unconfirmed*.
- I then re-checked the high-severity items and a sample of the others against the code, the released binary and the CI logs. Those items are marked **checked**.
- Severity:
  - **High**: security hole, crash, or a feature broken in normal use.
  - **Medium**: wrong behaviour in a realistic case.
  - **Low**: minor, or robustness only.
  - **Opt**: performance or CI time.
- Origin:
  - "upstream" means the code came from jellyfin-desktop before the fork.
  - "fork" means this fork added it.
- Nothing was changed while reviewing.

## Priority 1: security (web page can control the PC)

The Jellyfin web page runs inside the app and talks to native code through QWebChannel. Every public method of every registered component is callable from whatever page is loaded (`src/core/ComponentManager.cpp:88`). If a server is malicious, or metadata on a server contains script (XSS), that page can do the following.

| ID | Where | What | Status |
|---|---|---|---|
| S1 | `src/player/PlayerComponent.h:110`, `.cpp:1566` | `player.userCommand(str)` passes the string to `mpv_command_string`. mpv's `run`/`subprocess` commands start any program. No page JS uses it; only the keymap does, through `registerHostCommand`. | High, **checked**, upstream |
| S2 | `src/system/SystemComponent.cpp:562` | `openExternalUrl` passes any URL to `QDesktopServices::openUrl`. On Windows that includes `file://server/share/x.exe`, `ms-msdt:` and `search-ms:`. It is reachable from server-supplied links through `NativeShell.openUrl`. | High, **checked**, upstream |
| S3 | `src/settings/SettingsComponent.cpp:377-472` | The page can write any setting, including hidden ones. Examples: `main.ignoreSSLErrors=true` permanently accepts bad certificates; `path.startupurl_desktop` changes the start page; `other.other_conf` sets raw mpv options. | High, upstream |
| S4 | `src/ui/webview.qml` | No navigation policy. A same-window link to another site keeps the bridge and `jmpInfo`, so S1–S3 then apply to that site. | High, upstream |
| S5 | `src/player/PlayerComponent.cpp:340` | The page-supplied User-Agent is put unescaped into `loadfile` options. A comma injects extra per-file mpv options. | Medium, upstream |
| S6 | `src/system/SystemComponent.cpp:544` | `networkAddresses()` and `debugInformation()` give LAN IPs and file paths to any page. | Low, upstream |
| S7 | `dev/appimage/AppRun:7` | The AppImage turns off the Chromium sandbox (`QTWEBENGINE_DISABLE_SANDBOX=1`). | Low, upstream (Linux only) |

**Suggested fix:**
- Remove `userCommand` from the page interface.
- Allow only `http`, `https` and `mailto` in `openExternalUrl`.
- Allow-list the settings the page may write.
- Bind the bridge to the bundled page and the chosen server's origin, as `docs/specs/bridge-inventory.md` already proposes.

## Priority 2: bugs that affect normal use

| ID | Where | What | Status |
|---|---|---|---|
| B1 | `src/CMakeLists.txt:229-230` | The non-AVX2 libmpv fallback has never worked. `/DELAYLOAD` is set on a static library, so it is ignored. The released exe imports `libmpv-2.dll` normally (`objdump` shows an empty delay-import table). On a CPU without AVX2 the app crashes when playback starts, and the 121 MB `libmpv-fallback.dll` is never used. | High, **checked** in the release binary, upstream |
| B2 | `src/ui/WindowManager.cpp:329-363` | Leaving fullscreen is never recorded. `m_previousVisibility` never holds FullScreen, so `wasFS` is always false. After the first fullscreen, the app thinks it is still fullscreen. This affects the video player's fullscreen state and refresh-rate switching. | High, **checked**, upstream |
| B3 | `src/system/SystemComponent.cpp:232,244` | IPv6 server addresses can't connect. `QUrl::host()` drops the brackets, so `http://[fd00::10]:8096` becomes `http://fd00::10:8096`. `tests/test_systemcomponent.cpp:123-125` expects this wrong output. | High for IPv6 users, **checked**, upstream |
| B4 | `native/nativeshell.js:595-597` | "Reset Saved Server" sends the page to a `file:` URL that doesn't exist on disk (the page lives in qrc). Result: "Error loading client". | High, **checked**, upstream |
| B5 | `native/mpvAudioPlayer.js:343` | In the music player, volume 0 is saved as 100%, so the next track plays at full volume. | Medium, **checked**, upstream |
| B6 | `src/player/PlayerComponent.cpp:1040-1050` | External subtitles are downloaded synchronously on the GUI thread, so the window freezes until the download finishes. | Medium, **checked**, upstream |
| B7 | `src/player/PlayerComponent.cpp:1005-1013`, `mpvVideoPlayer.js:359` | When the chosen audio stream is external, JS sends `null`, and C++ sets `aid=no`: no audio. *Unconfirmed*: a DirectStream remux may also pick a track that isn't there. | Medium, upstream |
| B8 | `src/ui/webview.qml:47-57` | F11, Alt+Enter and page fullscreen don't restore a maximized window. Only Escape does. | Medium, upstream |
| B9 | `src/ui/webview.qml:332-338` | "Open in new window" opens the hovered link, not the requested one. Keyboard, remote and `window.open` use open nothing, or a stale link. | Medium, upstream |
| B10 | `src/settings/SettingsComponent.cpp:256-276` | A config file that fails to parse is overwritten with defaults and no backup, so the saved server and all settings are lost. | Medium, upstream |
| B11 | `src/main.cpp:625` | The fatal-error dialog is unreachable: `qFatal` aborts first, so startup errors are a silent crash. | Medium, upstream |
| B12 | `src/main.cpp:206-221` | Non-ASCII command-line values (`--config-dir`, `--profile`) are garbled by `fromLatin1`. | Medium, upstream |
| B13 | `native/inputPlugin.js:205-214,341-357` | `Events.off` is called without the handler, so nothing is removed. Handlers pile up each time playback switches between the audio and video players, which duplicates media-key and SMTC updates. | Medium, upstream |
| B14 | `src/taskbar/QWinTaskbarStubs.h` | The Windows taskbar buttons and progress bar are empty stubs (15 empty methods), but "Enable Windows Taskbar Integration" is a visible setting that defaults to on. | Medium, upstream |
| B15 | `src/ui/EventFilter.cpp:21,31` | The allow-list says `"Media FastForward"`, but Qt's key name is `"Media Fast Forward"`, so the fast-forward media key never reaches the player. | Low, **checked**, upstream |
| B16 | `src/player/AlbumArtProvider.cpp:92,305` | Aborting an old artwork request emits "unavailable" for the new item, so artwork flickers. | Low, upstream |
| B17 | `native/mpvVideoPlayer.js:177` | A late `playing` event after `stop()` throws on the nulled `_currentPlayOptions`. | Low, upstream |
| B18 | `native/mpvAudioPlayer.js:17-22,117` | A second `stop(true)` during a fade leaves the first promise pending forever. | Low, upstream |
| B19 | `src/player/PlayerComponent.cpp:99-102` | At startup, two threads can call `mpv_wait_event` before the wakeup callback is replaced. | Low, upstream |
| B20 | `external/mpvqt/src/mpvcontroller.cpp:400-445` | `setProperty` and `command` never free the `mpv_node` they build: a small leak on every seek, pause and so on. | Low, upstream dependency |
| B21 | `src/ui/WindowManager.cpp:608,831` | The last screen is saved as `ScreenName` but read as `lastusedscreen`, so it is never restored. | Low, upstream |
| B22 | `src/ui/webview.qml:328` | The error page links to `file://undefined` because `logFilePath` doesn't exist. | Low, upstream |
| B23 | `resources/inputmaps/xbox-controller-*.json` | Duplicate keys: the last entry wins, so one button action is lost. | Low, upstream |
| B24 | `src/taskbar/TaskbarComponentWin.cpp` | The SMTC Play and Pause buttons both send `play_pause`, so a hardware "Play" while playing pauses. | Low, upstream |

## Chromecast (added by this fork)

| ID | Where | What | Status |
|---|---|---|---|
| C1 | `src/cast/CastDiscovery.cpp:377-432` | Refreshes are scheduled per record, but the refresh query lists the TV's name record as already known. If a TV gives its address record a shorter TTL than its name record, it won't re-send the address, and the TV drops out of the list for up to about 37 minutes. *Unconfirmed* whether real Chromecasts use different TTLs; a receiver that uses 120 s on every record does not trigger it. | Medium, **checked** logic, fork |
| C2 | `src/cast/CastDiscovery.cpp:272-317,396-408` | Records from every mDNS service on the LAN (printers, AirPlay, phones) are cached and drive Cast refresh queries. On busy networks that means extra traffic and work. TTLs are also uncapped. | Medium, **checked**, fork |
| C3 | `native/desktopCastPlayer.js:275-328` | Switching from TV A to TV B, then failing to connect to B, leaves the cast player active with no session, so commands fail silently. | Medium, fork |
| C4 | `native/desktopCastPlayer.js:287-292` | On a device switch, no `playbackstop` is sent for TV A. | Low, fork |
| C5 | `native/desktopCastPlayer.js:294,525-528` | Some `sendMessage` promises have no `.catch`. A missing apiClient throws and makes pairing wait the full 45 s. | Low, fork |
| C6 | `src/cast/CastMessage.cpp:51-53,95-108` | Over-long protobuf tags and varints are accepted instead of rejected. Bounds checks are correct, so nothing crashes. | Low, fork |
| C7 | `src/cast/CastDiscovery.cpp:272-279` | SRV data isn't checked against its own record length. Reads stay inside the packet. | Low, fork |
| C8 | `src/cast/CastComponent.cpp:243-253` | A receiver that keeps dropping right after each rejoin is retried forever, because each rejoin resets the 10-minute window. | Low, fork |
| C9 | `src/cast/CastDiscovery.cpp:779-794` | Every packet on the mDNS group, queries included, triggers a full republish and reschedule. | Opt, fork |

Cast test gaps:
- Every record in a test has the same TTL, and no test includes other services' records.
- Untested: liveness timeout, PING→PONG, device switching, malformed varints, and all of the JS.
- `docs/specs/cast-options.md` still says 27 checks; there are 39.

## Build, CI and release

| ID | Where | What | Status |
|---|---|---|---|
| R1 | `.github/workflows/build-windows.yml:57,67` | The two ~120 MB libmpv DLLs shipped in releases are downloaded from SourceForge without a checksum. `vc_redist`, Inno Setup and `install-qt-action` are not pinned either. | High (supply chain), upstream |
| R2 | `.github/workflows/test.yml:34-42` | The `test` check has failed on every master push since `9c63334`. All 5 tests pass; lcov 2.4 then errors on `CastSession.cpp:64` ("inconsistent"), so coverage is never uploaded. | Medium, **checked**, fork-triggered |
| R3 | `VERSION`, `bundle/win/JellyfinDesktop.iss.in:9` | Every release is named `2.1.0-pre2`, the same as upstream (same AppId too), so fork builds can't be told apart in Apps & Features. | Medium, fork process |
| R4 | `.github/workflows/release-windows.yml:45,107` | It checks for an existing release, but not an existing tag. If the tag already exists, the release attaches to the old commit. | Medium, fork |
| R5 | `bundle/win/JellyfinDesktop.iss.in:83-86` | The VC runtime check only tests that the DLL exists, not its version. An old runtime can make the app crash at start. | Medium, upstream |
| R6 | `.github/workflows/coverage-comment.yml:29,37` | It trusts the PR number from an artifact a fork PR controls, so it can post text on any PR. | Medium, upstream |
| R7 | `src/system/SystemComponent.cpp:703` | The update check looks at upstream `jellyfin/jellyfin-desktop` releases. *Unconfirmed*: fork users may be told to "update" to upstream, which would replace the fork (same AppId). | Medium, fork-relevant |
| R8 | `debian/rules`, `debian/control` | Debian packaging can't build this fork (missing `USE_STATIC_MPVQT`). It has never run here. | Low |
| R9 | `cmake/CompilerFlags.cmake:28` | `-flto` is added at link time only, so it does nothing. | Low |
| R10 | `dev/windows/setup.bat:189`, `CompleteBundleWin.cmake.in:64` | Local Windows packaging: an unquoted 7-Zip path, and the VC runtime is looked for in the wrong folder. | Low |
| R11 | `dev/appimage/Dockerfile:100-103` | The library-flattening loop can fail depending on `find` order. | Low |
| R12 | Windows package | Ships unneeded files: QML debug plugins, `opengl32sw.dll` (20 MB), and an NMEA position plugin that can't load. | Opt |
| R13 | workflows | Windows builds three times per commit (branch push, master push, release). Qt isn't cached (1m42s), and Inno ultra compression takes 203 s. | Opt |

## Platform (Linux/macOS mostly)

| ID | Where | What | Platform |
|---|---|---|---|
| P1 | `src/input/InputLIRC.cpp:144-147` | Without `--release` configured in lircd, one remote key press auto-repeats forever. | Linux, High for LIRC users |
| P2 | `src/input/InputCEC.cpp:158-189` | The CEC adapter is never retried after a failed open. | Linux, Medium |
| P3 | `src/input/InputComponent.cpp:362-393` | Holding a button repeats toggle actions too (fullscreen, play/pause): about 16 flips a second. | Linux, macOS, Medium |
| P4 | `MprisComponent.cpp:907`, `InputAppleMediaKeys.mm:232-294` | The previous item's artwork and metadata stay on the next item. | Linux, macOS, Medium |
| P5 | `src/display/DisplayComponent.cpp:207` | The refresh rate isn't restored after a crash or quit during playback on X11. *Unconfirmed* on Windows. | Linux X11, Medium |
| P6 | `src/power/PowerComponentDBus.cpp:78` | Power calls report failure even when they succeed. | Linux, Low |
| P7 | MPRIS | Spec deviations: rate 0 is below MinimumRate, and Position is sent in PropertiesChanged. | Linux, Low |

## Performance (all platforms)

- **O1.** Every window resize or move writes the settings file and sends the whole settings section to the page. See `WindowManager` and `SettingsSection::setValue`.
- **O2.** The log level defaults to debug and rotates only at startup, so the log grows without limit within a session.
- **O3.** The display is fully re-scanned after every playback, even with auto-switch off (`DisplayComponent.cpp:207-215`).
- **O4.** Position updates go to JS at 10 Hz, and buffered-range updates aren't de-duplicated.
- **O5.** The user's extra mpv config is applied twice per `queueMedia`.
- **O6.** `EventFilter` looks up a setting on every mouse move.

## Not problems (checked and fine)

- Time units: ticks, ms, seconds and µs are converted correctly in the players, Cast and MPRIS.
- Cast framing and partial reads, the 64 KiB cap, `finish()` guards, and object lifetimes.
- mDNS compression-loop limit, goodbye handling, and the known-answer half-TTL rule.
- Windows 23.976 vs 24 Hz matching, and display lookup under high DPI.
- The released ZIP matches `SHA256SUMS.txt`.
- Cast logs never contain tokens, payloads or receiver IPs.

## Fix status (2026-12-11)

Items first left for later (S7, B20, P3, P4, P7, O4, O5 and the rest of R1 and R8) were done in a second round the same day, at the owner's request. `v2.1.0-pre2-fork.3` had already been published from `13bc05f` (first round only), so the second round ships as `v2.1.0-pre2-fork.4`. O1 turned out to be already fixed; see its row.

The owner chose to fix all four groups (security, everyday bugs, Chromecast, build/CI/release) and to implement the Windows taskbar integration rather than hide the setting. Each group was built, tested and committed separately on `claude/sleepy-bardeen-yxb1o7`.

**How the fixes were checked:**
- Linux, Qt 6.9.3, Debug: full build with no warnings, and 5/5 test suites passing after every commit (`test_systemcomponent` 53 checks, `test_cast` 52, `test_settings` 28).
- JavaScript: `node --check`, plus throwaway Node scripts with fake components for `inputPlugin.js`, `desktopCastPlayer.js` and the update version comparison.
- Windows-only code (the delay-load hook, wide-character arguments, the taskbar, installer and bundle changes) can't be compiled on Linux. It is checked by the Windows CI build after the push; see the release notes for the result.

Status values:
- **Fixed**
- **Partly**: some of the problem is fixed; the rest is listed.
- **Left**: not changed, with the reason.

### Security

| ID | Status | Commit | Change |
|---|---|---|---|
| S1 | Fixed | 81bfe04 | `userCommand` is a private slot: the keymap still reaches it by name, and the page can't. |
| S2 | Fixed | 81bfe04 | `openExternalUrl` accepts only `http`/`https` with a host, and `mailto`. |
| S3 | Fixed | 81bfe04 | The page can write only settings that are visible in visible sections, plus `main.userWebClient` (http/https or empty). Bulk set, remove and reset are no longer page-callable. Custom mpv options can't set scripts, IPC, config paths, logs or output files. |
| S4 | Fixed | 81bfe04, corrected for fork.5 | A link click to a different origin is opened in the browser instead of in the app window. Server redirects are still followed in the window, so sign-in flows that go through the server keep working. **Correction:** the first version said script navigation was also allowed. It isn't: Chromium reports `window.location = …` as a clicked link. That broke connecting in fork.3 and fork.4, because the bundled server chooser (`qrc:`) moves to the server that way, so the server opened in the system browser and the app kept spinning. Pages bundled with the app are now exempt. Checked in the real app with a fake server: before the fix the server opened in the browser; after it the server page loads in the window; from a server page, clicked and scripted links to another site still open in the browser, same-site links and a server redirect to another site stay in the window. |
| S5 | Fixed | 81bfe04 | The User-Agent is length-quoted (`%N%`), so commas can't add options. |
| S6 | Fixed | 81bfe04 | `networkAddresses` and `debugInformation` are no longer page-callable. |
| S7 | Fixed | 65dce48 | The sandbox works with the bundled loader: tested on the CI AppImage, the renderer ran in its own user and PID namespaces with seccomp. `AppRun` turns it on when a probe for user, PID and network namespaces succeeds, and turns it off with a message when running as root or when the host blocks them (Ubuntu 24.04's AppArmor rule, some hardened kernels). Not tested on a real distribution that blocks them. |

### Everyday bugs

| ID | Status | Commit | Change |
|---|---|---|---|
| B1 | Fixed | 5d1112f, 50a7f6c | `/DELAYLOAD` is on the executable. A delay-load hook loads `libmpv-fallback.dll` on CPUs without AVX2. CI fails if the exe doesn't delay-load `libmpv-2.dll`. |
| B2 | Fixed | 5d1112f | Fullscreen state is tracked in its own member. |
| B3 | Fixed | 5d1112f | IPv6 hosts are re-bracketed. The test that expected the wrong output was corrected. |
| B4 | Fixed | 81bfe04 | "Reset Saved Server" calls `window.showServerSelection()`, which clears the server and loads the bundled page. |
| B5 | Fixed | 5d1112f | Volume is saved as 0–1. |
| B6 | Fixed | 5d1112f | Subtitles load with `mpv_command_async`, and errors are logged from the reply. |
| B7 | Fixed | 5d1112f | An audio index that isn't in mpv's track list, or `null`, becomes `auto`. The DirectStream case is covered by the same check. |
| B8 | Fixed | 81bfe04 | F11, Alt+Enter and page fullscreen go through `window.setFullScreen`. |
| B9 | Fixed | 81bfe04 | New-window requests open `request.requestedUrl`. |
| B10 | Fixed | 5d1112f | A non-empty config file that fails to parse is copied to `<name>.broken` before defaults are written. |
| B11 | Fixed | 5d1112f | `qCritical` instead of `qFatal`, so the error dialog shows. |
| B12 | Fixed | 5d1112f | Arguments come from `CommandLineToArgvW` on Windows and `fromLocal8Bit` elsewhere. |
| B13 | Fixed | 5d1112f | Handlers are kept and removed with the same function. |
| B14 | Fixed | 63aff1e | New `WinTaskbar` (ITaskbarList3): Previous/Play-Pause/Next thumbnail buttons and a progress bar while playing. It re-adds them after an Explorer restart. |
| B15 | Fixed | 5d1112f | `"Media Fast Forward"`. |
| B16 | Fixed | 5d1112f | The old reply is disconnected before abort, and cancelled replies are ignored. |
| B17 | Fixed | 5d1112f | Optional chaining. |
| B18 | Fixed | 5d1112f | Cancelling a fade settles its promise, and a token stops superseded fades. |
| B19 | Fixed | 5d1112f | The wakeup callback is set before log messages are requested. |
| B20 | Fixed | 03cc4f1 | The static MpvQt build compiles a copy of `mpvcontroller.cpp` with the four missing `freeNode` calls; the submodule is untouched, and configuring fails if an MpvQt update changes those lines. LeakSanitizer: 1000 rounds of the four calls leaked 197 038 bytes before, nothing after. Upstream MpvQt (1.2.1 and master) still has the leak. |
| B21 | Fixed | 5d1112f | One key name, read and written. |
| B22 | Fixed | 81bfe04 | The broken link is replaced with text. |
| B23 | Fixed | 3eb1954 | Shadowed duplicates removed (the entry that was actually in effect is kept, so behaviour is unchanged). |
| B24 | Fixed | 63aff1e | SMTC Play sends `play`, and Pause sends `pause`. |

### Chromecast

| ID | Status | Commit | Change |
|---|---|---|---|
| C1 | Fixed | 40d509f | Each record that is due for refresh is asked about. A record that is about to expire is left out of the known answers. |
| C2 | Fixed | 40d509f | Only records that belong to Cast services are cached. TTLs are capped at 4500 s. Unreferenced records are pruned. |
| C3 | Fixed | 8268201 | The player tracks whether it holds a session, and releases itself when a switch fails. |
| C4 | Fixed | 8268201 | `playbackstop` is sent for the old item on a switch. |
| C5 | Fixed | 8268201 | `sendMessage` always returns a promise, and every caller handles rejection. |
| C6 | Fixed | 40d509f | Field 0, field numbers above 2^29−1 and overflowing varints are rejected. |
| C7 | Fixed | 40d509f | An SRV record must be at least 7 bytes, and its target must end inside the record. |
| C8 | Fixed | 40d509f | The give-up deadline is reset only after a rejoin has held for 60 s. |
| C9 | Fixed | 40d509f | Republishing and rescheduling happen only when `ingest` reports a change. |
| Tests | Fixed | 40d509f, e58adc9 | `test_cast` went from 39 to 52 checks: mixed TTLs, other services, PING→PONG, liveness, switching, malformed varints. The JS is checked with a throwaway Node script, not an automated test. |

### Build, CI and release

| ID | Status | Commit | Change |
|---|---|---|---|
| R1 | Fixed | f9e87ba, f8eaa05 | libmpv archives are pinned by SHA-256, `install-qt-action` is pinned to a commit, `vc_redist` is checked for a valid Microsoft Authenticode signature, and `curl -f` is used. Inno Setup 6.7.1 is downloaded from its GitHub releases, checked by SHA-256 and installed into the runner's temp folder, and CMake is given that `ISCC.exe`. |
| R2 | Fixed (unverified) | 0aa4434 | lcov ignores the "inconsistent" error. It is confirmed only once the `test` workflow passes on GitHub. |
| R3 | Fixed | f5e6374, 9e87a33 | `VERSION_SUFFIX` (e.g. `-fork.3`) reaches the app version, the installer's AppVersion and the file names. The release workflow derives it from the tag. The AppId stays upstream's on purpose: changing it would stop upgrades of existing installs. |
| R4 | Fixed | 9e87a33 | The release fails if the tag exists, checked before the build and again before publishing. |
| R5 | Fixed (unverified) | f5e6374 | The installer compares the registry VC runtime version with the bundled `vcruntime140.dll`. It relies on Inno's `GetVersionComponents`, so it is checked by the Windows CI build only. |
| R6 | Fixed | 0aa4434 | The PR number must be a plain number, and that PR's head commit must be the commit that was tested; otherwise nothing is posted. Backticks are stripped and the text is capped at 8000 bytes. |
| R7 | Fixed | 8d0a4f6 | The update check reads this fork's releases (`UPDATE_REPOSITORY`), including pre-releases. It skips drafts and links to other repositories. |
| R8 | Fixed | 6be32f8, b8dda30 | `debian/rules` builds with static MpvQt; `build-linux` publishes only from upstream. `debian/changelog` has a `2.1.0~pre2+fork4-1` entry (fork.3 shipped before this round, so the packaging change ships as fork.4). Building it showed MpvQt 1.2.1 needs Qt 6.7, so `debian/control` requires it and `build-linux` targets Ubuntu 26.04 and Debian 13 only. Built in a trixie container and installed in a fresh one with all libraries resolved. |
| R9 | Fixed | f5e6374 | The no-op `-flto` was removed. |
| R10 | Fixed | f5e6374 | The bundle step finds the VC runtime in `dev/windows/deps`. Every 7-Zip call in `setup.bat` uses the quoted path. |
| R11 | Fixed | 6be32f8 | The loop uses `if/then`, so `find` order no longer fails the step. |
| R12 | Partly | f5e6374 | The QML debugger plugins and the NMEA plugin are dropped. `opengl32sw.dll` is kept on purpose: it is Qt's fallback on PCs with no working OpenGL driver (VMs, Remote Desktop). |
| R13 | Fixed | f9e87ba | Qt is cached. `claude/**` pushes wait 45 s and cancel when the same commit is on master. Push builds use `lzma2/fast`; releases keep ultra. `brew update` was dropped on macOS. |

### Platform

| ID | Status | Commit | Change |
|---|---|---|---|
| P1 | Fixed | 8957ad9 | Until a `_UP` event is seen, each LIRC event is a single key press, not a held key. |
| P2 | Fixed | 8957ad9 | The port is cleared after a failed open, so the next scan retries. |
| P3 | Fixed | 4cdae61 | Only stepping actions repeat while held: arrows, seek and step, volume, audio and subtitle delay. Toggles and anything not on the list fire once per press. 30 test rows. |
| P4 | Fixed | e7ee976 | MPRIS ties artwork to the item the player loaded and drops it when the next item loads or has none; the length resets per item. macOS starts each item's now-playing info empty. New `test_mpris`; with the fix disabled 3 of its checks fail. macOS is checked by the CI build only. |
| P5 | Fixed | 3eb1954 | The mode is restored on quit. *Not fixed*: a crash still leaves the mode changed. |
| P6 | Fixed | 8957ad9 | Errors are read from the `QDBusMessage` type. |
| P7 | Fixed | 344e383 | Rate 0 from a client pauses; rates from the page are clamped to MinimumRate..MaximumRate and 0 is ignored; Position is no longer sent in PropertiesChanged. |

### Performance

| ID | Status | Commit | Change |
|---|---|---|---|
| O1 | Fixed | 3eb1954 | *Correction:* the settings file was never written on each change. A 30 s debounce timer (from upstream) already batches window-state writes. The real cost was sending each change to the page, which stopped in 3eb1954. |
| O2 | Fixed | 3eb1954 | The log rotates at 50 MB during a session. |
| O3 | Fixed | 3eb1954 | No re-scan when no mode was switched. |
| O4 | Fixed | 3fecc06 | Position updates every 250 ms of playback (the rate browsers fire `timeupdate`), seeks still at once. Buffered ranges are rounded to whole seconds and sent only when they change. Not checked in real playback here. |
| O5 | Fixed | 3fecc06 | `setVideoConfiguration` no longer applies the custom options itself; its callers apply them once, last. |
| O6 | Fixed | 3eb1954 | The setting is read only for key and wheel events. |
