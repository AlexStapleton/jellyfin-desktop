# Windows build and packaging

## WIN-1 — Produce a reproducible x64 test artifact

**Inputs:** Starting revision and existing CI pins. Inspect [build-windows.yml](../../.github/workflows/build-windows.yml), [common.bat](../../dev/windows/common.bat), and the existing setup, build, test, and bundle scripts.

- Use the existing Windows workflow and `windows_all` packaging target. Capture the exact commit, Qt and mpv pins, mpvqt submodule SHA, architecture, and CI run or local build details. Update [Windows setup instructions](../../dev/windows/README.md) to match the checked pins.
- The workflow already supports manual dispatch and uploads `windows-x64-portable`. Use a ref that contains the intended commit. If dispatch is unavailable, use the documented Windows setup, build, and bundle scripts. Record a missing Windows runner as a blocker.
- Keep the portable ZIP as the primary lab artifact. Check that the app, Qt WebEngine process and resources, QML modules, VC runtime, and mpv libraries are present. Preserve the x64 fallback path for CPUs without x86-64-v3 support.
- **Done:** Windows builds and packages successfully, the portable archive is retrievable, and the artifact identity can be matched to the test results. Send that identity to GPU-1, SRV-2, and CAST-1.

## WIN-2 — Check WebEngine packaging

**Needs:** WIN-1. Inspect [CompleteBundleWin.cmake.in](../../CMakeModules/CompleteBundleWin.cmake.in), [portable packaging](../../CMakeModules/PreparePortableZip.cmake.in), and [upstream PR #1321](https://github.com/jellyfin/jellyfin-desktop/pull/1321).

- Verify whether the release archive contains the runtime ControlsDelegates module and whether tooltips and JavaScript dialogs render. If missing, adapt the upstream deployment change in the shared bundle step and preserve packaging for installer and ZIP.
- Status (2026-12-10): the fork's deployment fix and CI archive check are on the working branch. Upstream `master` at `1539cc8` still lacks the fix.
- **Done:** A clean Windows machine can launch the unpacked app and render the tested dialogs. Record package contents and the runtime result.

## WIN-3 — Establish Windows smoke checks

**Needs:** WIN-1 and WIN-2 for the packaged baseline. Reuse [test.bat](../../dev/windows/test.bat) and [CTest registration](../../tests/CMakeLists.txt).

- Run the four existing tests. Smoke launch, sign-in, play, stop, and close. Check that the app exits and its WebEngine child processes are cleaned up. Keep the artifact and test host identifiable.
- **Done:** The roadmap records CTest and installed or portable application results separately. Send shutdown failures to REL-1.

### Run the portable Windows check

1. Download `windows-x64-portable` from the latest **build-windows** run for the working branch `claude/sleepy-bardeen-yxb1o7`, or from a run linked in the roadmap. Extract the GitHub artifact and the application ZIP inside it into a new folder. Find `Jellyfin Desktop.exe` beside the `portable` marker. Each extracted build stores its test profile beside the executable.
2. Launch the app, connect to Server 12.4, and play a known title. Open **Playback Info** from the player controls and record the hardware decoder and playback method. Stop playback using the player controls, then close the window. If the app is configured to minimize to the tray, exit from its tray menu.
3. Check Task Manager for `Jellyfin Desktop.exe` and its `QtWebEngineProcess.exe` children. If there is a freeze or crash, note the approximate time and save the corresponding Windows **Application Error** event and client log. The portable client log is in `data/profiles/<profile-id>/logs` next to the executable.
4. Record the Actions run, server version, GPU and driver, title codec, and whether closing after stopping playback exited normally. Use a separate folder for the mpvqt shutdown candidate so its portable profile stays independent of the preview.
