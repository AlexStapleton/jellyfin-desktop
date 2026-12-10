# Windows preview and maintenance

## REL-1 — Triage reliability on the preview artifact

**Needs:** A Windows artifact from WIN-1 and the relevant smoke results from WIN-3. A failed shutdown check is an input to this task. Use the same revision and dependency pins as the compatibility results.

- Reproduce clean shutdown after playback and measure memory use when opening and leaving a large library. Record OS, GPU, layout and library size, process behavior, and comparison with Jellyfin Web. Start with [WindowManager.cpp](../../src/ui/WindowManager.cpp), [main.cpp](../../src/main.cpp), and [Log.cpp](../../src/utils/Log.cpp) if the evidence points to Desktop lifecycle or logging.
- For the Radeon 780M exit crash, use the [recorded baseline](../../ROADMAP.md#6-release-and-maintain-the-fork). Compare an idle exit and an exit after stopping the same title. If needed, compare Copy and Disabled separately. Collect a redacted debug log and any new Event Viewer report. Trace `PlayerComponent::stop()`, QML engine teardown, and mpvqt render context ownership through [MpvVideoItem.cpp](../../src/player/MpvVideoItem.cpp). The video decoder and OpenGL renderer are separate. Use the evidence to determine whether a Desktop lifecycle change, a driver issue, or both need attention.
- mpvqt 1.2.1, which moves OpenGL context cleanup into the renderer destructor, was merged upstream as upstream PR #1313 on 2026-11-30. The working branch carries the same pin. Re-test shutdown after future mpvqt or Qt updates.
- **Done:** Each report is recorded as reproduced, not reproduced under the stated conditions, or blocked. Link the investigation to [shutdown #1352](https://github.com/jellyfin/jellyfin-desktop/issues/1352) or [memory #1359](https://github.com/jellyfin/jellyfin-desktop/issues/1359) where applicable.

## REL-2 — Wire repeatable checks into the development workflow

**Needs:** Stable checks from WIN-3 and SRV-2. Add focused regression checks from GPU-2 or SEC-2 when those changes land.

- Use [test.yml](../../.github/workflows/test.yml) and [build-windows.yml](../../.github/workflows/build-windows.yml) as entry points. Keep existing Linux CTest coverage. Add deterministic Windows build or package checks and label results with the exact revision. Keep manual instructions for GPU, real receiver, and any server fixture checks that CI cannot run.
- **Done:** A contributor can find the artifact and test results for a change. The check record distinguishes passed, failed, blocked, and not run.

## REL-3 — Review and publish a Windows preview

**Needs:** WIN-3, a GPU-1 disposition and GPU-2 fix or documented limitation if needed, and SRV-2/3 results for the core compatibility flows. Include applicable security results and the Cast scope decision.

- Review any release-blocking defects and agree on acceptable limitations. Prepare the package, build metadata, changelog, supported server versions, and reporting instructions. Publish fork releases with [release-windows.yml](../../.github/workflows/release-windows.yml) ([how to release](../releases/README.md)). Upstream's [build workflow](../../.github/workflows/build.yml) remains the multi-platform path.
- **Done:** The preview is traceable to the artifact tested on Windows. Record the approved scope and release link in the roadmap when published. Re-run affected checks on upstream merges, dependency updates, and new server versions.
