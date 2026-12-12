# Second code review, 2026-12-11 (evening)

Reviewed commit: `f7c62ab` (master after release `v2.1.0-pre2-fork.5`).

The [first review](2026-12-11-full-review.md) ran this morning. Its fixes shipped in fork.3 and fork.4. One of them (S4, the link check) broke connecting to a server, which fork.5 fixed. This second pass therefore had two goals:

1. find what the first review missed, with more weight on speed (startup, idle CPU, playback work, download size and CI time);
2. re-check every change made since the first review, because those changes had already caused one regression.

## How the review was done

- Five independent reviewers each took one area:
  1. playback (`src/player`, the mpv JS players)
  2. startup, window and the web bridge (`src/main.cpp`, `src/core`, `src/ui`, `src/system`, `src/settings`, `native/*.js`)
  3. platform integration (input, display, power, taskbar, MPRIS, macOS media keys)
  4. Chromecast (`src/cast`, `desktopCastPlayer.js`)
  5. build, CI and packaging (download size, CI time, an end-to-end smoke test)
- They were told not to repeat first-review items unless the fix was wrong or incomplete.
- The startup reviewer ran the real app against a fake Jellyfin server and a fake sign-in provider. The playback reviewer tested libmpv behaviour with small C programs against libmpv 0.37. The build reviewer downloaded the fork.5 package and read the CI logs and step timings.
- I re-checked the findings before fixing them. Items marked **reproduced** were run in the real app or against libmpv, before and after the fix.
- Severity:
  - **High**: security hole, crash, or a feature broken in normal use.
  - **Medium**: wrong behaviour in a realistic case.
  - **Low**: minor, or robustness only.
  - **Opt**: performance, size or CI time.

## Decisions

- **Custom mpv options (P-1).** The owner chose an allow-list: the "Manual MPV Configuration" box accepts only known video, audio and subtitle tuning options. Anything else is ignored and logged. The alternatives were to keep a block list with the holes closed, or to remove the box.
- **SSO (U-2).** The link check stays. The origin the bundled start page moved to (the user's server) is always allowed in the window, so a sign-in provider can send the user back.
- **MPRIS artwork as a file** (platform item 10) is left for later: it is an optimisation and needs a cache directory.
- **A Windows smoke test** (starting the packaged app on the Windows runner) is left for later. The Linux smoke test runs on every push.

## Findings and status

Commits are on master after the merge described in the ROADMAP.

### Startup, window and the web bridge

| ID | Severity | What | Status |
|---|---|---|---|
| U-1 | High | **Reset Saved Server reconnected to the old server at once** (reproduced). The chooser read the saved server from a stale snapshot: the cached user script and its own `sessionStorage`. The first review's B4 fix was incomplete. | Fixed in 21ab94a. The chooser waits for `initCompleted` (native values, 3 s cap) before auto-connecting. Checked: after reset the chooser shows the server list and the saved server is empty. |
| U-2 | High (SSO users) | **SSO sign-in could not return to the server** (reproduced). An identity provider that sends the user back with a script (`window.location`) was treated as a link to another site and opened in the system browser. Regression from first-review S4. | Fixed in 21ab94a, as decided above. Checked with a fake identity provider: the return stays in the window and nothing goes to the browser. |
| U-3 | Medium | **`--tv` and `--desktop` did nothing** (reproduced), and input-map `set_setting`/`cycle_setting` on hidden settings was refused. Native code went through the page filter added by first-review S3. | Fixed in 21ab94a. Native callers use `setValueInternal`; only the page-callable `setValue` is filtered. The page still can't reach input-map commands (`sendAction` and the slots are not exposed). Checked: `--tv` sets `layout`, and `ignoreSSLErrors` is still refused from the page. |
| U-4 | Medium | **Any page could crash the app** with `api.settings.allValues("<unknown>")` (reproduced): a null section was dereferenced. Upstream. | Fixed in 21ab94a (`allValues` and `removeValue`). Checked: the call returns `null` and the app keeps running. |
| U-5 | Opt | The CA bundle (about 120 certificates) was parsed on the GUI thread for every connectivity check and artwork request: about 25–85 ms each on Linux. | Fixed in 21ab94a: parsed once per run. |
| U-6 | Low | `openExternalUrl` used `QUrl::StrictMode`, so a server link with a space, `\|` or a stray `%` silently did nothing. | Fixed in 21ab94a: TolerantMode with the same scheme and host check. Unit-test rows added. |
| U-7 | Low | The zoom-change connection used the wrong signal signature, so it never connected (a warning on every start). Upstream. | Fixed in 21ab94a. |
| U-8 | Opt | The update check ran on every page load with a new network manager. The GitHub API allows 60 unauthenticated requests an hour. | Fixed in 21ab94a: once per run, later pages get the cached answer; a failed check is retried on the next load. |

### Playback

| ID | Severity | What | Status |
|---|---|---|---|
| P-1 | High | **The custom mpv option filter could be bypassed** (reproduced against libmpv): blocked options passed with an `options/` or `file-local-options/` prefix, and `stream-dump` (and other options that write files) was not blocked. A page could make mpv save a download to any path. Incomplete first-review S3 fix. | Fixed in 64860bc, as decided above. Keys are normalised; any key with `/` is refused; keys naming files, paths, dirs, scripts, IPC, dumps, logs, lavfi or free-form `-o` strings are refused; the rest must be on the allow-list (about 340 of libmpv 0.37's 825 options); `profile` accepts only built-in profiles. `glsl-shaders` is now refused (it loads files from any path). Checked in the real app: `deband=yes` applied; `options/input-ipc-server`, `stream-dump`, `glsl-shaders` refused, no IPC socket created. 40 unit-test rows. |
| P-2 | Medium | An external subtitle selected itself when its download finished, overriding what the user chose meanwhile (reproduced). Side effect of first-review B6. | Fixed in 7e485af. External tracks are added with `auto`; when the download finishes the current choice is re-applied, and replies from older choices are ignored. Checked against libmpv with a slow HTTP server: external then Off stays off, slow c then fast d keeps d. |
| P-3 | Low–Med | The previous item's artwork could be attached to the next item when the next item has none: an in-flight download wasn't cancelled. | Fixed in 2701c2f. New test with a held HTTP response; it fails without the fix. |
| P-4 | Low–Med | Choosing an external audio track during playback silenced playback. Incomplete first-review B7. | Fixed in b38aec7: the player asks for automatic selection instead of turning audio off. |
| P-5 | Low | The OS media controls were told speed 1.0 after every play/resume, whatever the real speed. | Fixed in ca741a9. |
| P-6 | Opt | The page sent the playback position to the app twice over (about 6 calls a second). | Fixed in d70f887: the 500 ms poll is gone; `timeupdate` (every 250 ms of movement, seeks included) covers it. |

### Platform integration

| ID | Severity | What | Status |
|---|---|---|---|
| L-1 | Medium | A CEC adapter that is detected but can't be opened was retried forever, keeping the CEC thread busy and logging an error about every second. Regression from first-review P2. | Fixed in 8401e81: back-off from 10 s doubling to 5 min, quick re-scans, a 3 s open timeout, one log line per state change. Also fixed: an uninitialised timer that could crash CEC shutdown. |
| L-2 | Medium | macOS: every track's artwork leaked (the file is built without ARC). Upstream. | Fixed in 97a56ce (released after use; not compiled yet, macOS CI is waiting for a runner). |
| L-3 | Low–Med | After a playback error, the Windows taskbar progress, thumbnail buttons and media overlay stayed up. | Fixed in 628c5ba (Windows, compiled by CI). macOS already handled errors; MPRIS follows the page. |
| L-4 | Opt | The gamepad thread woke 20 times a second even with no controller (Linux). | Fixed in 50d5a1b: 500 ms between polls with no controller, 50 ms with one; shutdown wakes the thread at once. |
| L-5 | Opt | Every analog-stick movement was written and flushed to the log file. | Fixed in 50d5a1b. |
| L-6 | Low | The LIRC repeat count was parsed as decimal; lircd sends hex. | Fixed in f63aebb. |
| L-7 | Low | Auto-repeat ran forever if a key release was lost (controller unplugged, Alt-Tab). | Fixed in 50d5a1b and dd0eb79: held input is cancelled on controller add/remove and when the app loses focus; detached joysticks are closed. Also fixed: a repeat timer was created per input device, and shutdown closed joysticks by the wrong id. |
| L-8 | Low | Windows: taskbar COM objects were released after Qt had shut COM down. | Fixed in 628c5ba: COM objects are released on `aboutToQuit`. |
| L-9 | Low | CEC callbacks touched shared state from libCEC's own thread. | Fixed in 8401e81: callbacks post their work to the CEC worker or the GUI thread. `usekeyupdown` is now read at start-up (a change needs a restart). |
| L-10 | Opt | X11 display code used the slow XRandR call that re-probes outputs. | Fixed in 88cf03b, with a fallback to the full call. |

### Chromecast

| ID | Severity | What | Status |
|---|---|---|---|
| K-1 | Medium | "Connected" was reported before the TV's receiver app had registered its message channel, so the first messages could be lost. This is a possible cause of the "Ready to Cast" stall listed in the ROADMAP; only a real TV can confirm it. | Fixed in 2d20b65. CONNECT is sent at once; connected is reported once the namespace is listed, asking again every second (30 s cap). New test; `fake_receiver.py --namespace-delay` reproduces it. Needs a real TV to confirm it is the stall's cause. |
| K-2 | Medium | Reloading the page while casting cut the page off from the session and erased the saved session. | Fixed in bad6ee7: the page adopts the native session after a reload. Checked with a JS harness (fails on the old player); not run in the full app. |
| K-3 | Low–Med | The first Play On menu listed only the first TV to answer; with no TVs every menu open waited 2.5 s. | Fixed in 08f9c39: waits only within 3 s of discovery starting, for a 300 ms quiet period (2.5 s cap). |
| K-4 | Low | A reconnect after a network blip took playback control back from local playback. | Fixed in c5df083. |
| K-5 | Low | Disconnect could stop a TV picked within the following second. | Fixed in fe9ca3b. |
| K-6 | Opt | After the first menu open, discovery woke the GUI thread every second for the rest of the run. | Fixed in 3d89254: a single timer at the earliest record expiry; interfaces checked every 30 s and on each menu open. New tests. |
| K-7 | Low | Network interfaces without IPv4 caused duplicate discovery packets. | Fixed in f15f4b7. (Qt's `setMulticastInterface` returns nothing, so the interface filter is the whole fix.) |
| K-8 | Opt | Every pairing waited for a server round trip before connecting to the TV. | Fixed in 08f9c39: the receiver id lookup starts when the menu opens. |

### Build, CI and packaging

| ID | Severity | What | Status |
|---|---|---|---|
| B-1 | Medium | The Windows package shipped the oldest Visual C++ runtime on the runner (14.29) although the app is built with 14.52. Incomplete first-review R5. | Fixed in 9e4e5c6: the runtime and its installer come from the toolset's own redist folder; CI fails if the runtime is older than the compiler. The installer removes bundled runtime DLLs left by an earlier install when the system runtime is used. |
| B-2 | Medium | `QtQuick.Dialogs` wasn't shipped on Windows, so file and colour pickers in web pages could not open. | Fixed in f107db1; the package check requires `QtQuick/Dialogs`. |
| B-3 | — | No test starts the app, so the fork.3 regression shipped. | Added in 192f8af and 2164c6a: `tests/smoke/connect_smoke.sh` runs the app under Xvfb against a fake server, in the Linux test job. Scenarios: connect, SSO return, Reset Saved Server. Each fails on the code that had the bug (fork.3 `webview.qml`; f7c62ab start page and link check) and passes now. |
| B-4 | Opt | About 32 MB (12 MB compressed) of unused files in the Windows package. | Fixed in bb06b0a: about 31 MB (12 MB compressed) removed: the DirectX shader compiler, Qt's own translations, three unused Quick Controls styles, `*.qmltypes`, unused runtime DLLs, `Qt6Xml.dll`, the touch plugin. The package check fails if any come back. |
| B-5 | Opt | CI time: Docker image export, slow apt installs, Qt installer building Python packages, docs-only commits running every build, overlapping branch builds. | Fixed in 5de1c99, f7dec60, d779051, af2fd05 and 2766ac0: AppImage exports only the file; `apt-get build-dep` without recommends; Python 3.14 for the Qt installer; docs-only pushes skip builds; superseded branch builds are cancelled (never master or a release). |
| B-6 | Low | The AppImage still used the system MpvQt with the leak fixed in first-review B20; unpinned download in its Dockerfile. | Fixed in 496af43 and 07e3ac0: bundled MpvQt, appimagetool 1.9.1 by checksum, base image by digest. Built locally; the AppImage passes the smoke test. |
| B-7 | Low | Stale release README, `ctest` without `--no-tests=error`, a default release tag that had to be bumped by hand. | Fixed in 4afda80: the release tag has no default (type it), README timings and update-check text corrected, `ctest --no-tests=error`. |

## Corrections to earlier notes

- The fork.5 release notes say a redirect sent by the server, as used by sign-in plugins, "is still followed in the app window". That is true for server redirects, but an identity provider that returns with a script was sent to the system browser until U-2.
- First-review O1 aside, the first review's S3 (custom mpv options), B4 (Reset Saved Server), B6/B7 (external tracks) and R5 (VC++ runtime) fixes were incomplete; see P-1, U-1, P-2, P-4 and B-1.

## Left for later

- ~~Windows smoke test: start the packaged app on the Windows runner.~~ Done 2026-12-12 (f051497): the CI upgrade check runs the installed app for 15 s, needs its window, and checks it exits cleanly on close.
- ~~AppImage: pin appimagetool's type2 runtime (still from a moving tag).~~ Done 2026-12-12: `dev/appimage/Dockerfile` downloads `runtime-x86_64` from type2-runtime's dated release `20251108`, checks its SHA-256 and passes it with `--runtime-file`.
- ~~MPRIS artwork as a cached file instead of a data URI.~~ Done 2026-12-12: saved to `<cache>/mpris-art/<sha1>.<ext>`, only the current image kept; data URI only if saving fails. Two new `test_mpris` checks.
- ~~Upgrading over an older install leaves the files removed in B-4 in the app folder.~~ Done 2026-12-12 (f051497): the installer deletes them (`*.qmltypes` excepted, spread over many folders); the CI upgrade check plants some and checks they go.
- `glsl-shaders` support, if wanted, would need a safe source (for example a fixed shader folder inside the profile).
