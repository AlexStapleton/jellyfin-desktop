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
- **Done:** A clean Windows machine can launch the unpacked app and render the tested dialogs. Record package contents and the runtime result.

## WIN-3 — Establish Windows smoke checks

**Needs:** WIN-1 and WIN-2 for the packaged baseline. Reuse [test.bat](../../dev/windows/test.bat) and [CTest registration](../../tests/CMakeLists.txt).

- Run the four existing tests. Smoke launch, sign-in, play, stop, and close. Check that the app exits and its WebEngine child processes are cleaned up. Keep the artifact and test host identifiable.
- **Done:** The roadmap records CTest and installed or portable application results separately. Send shutdown failures to REL-1.
