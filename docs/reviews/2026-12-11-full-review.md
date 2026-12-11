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
