# Optimization and GUI pass, 2026-12-12

Reviewed commit: `2e43acf` (master after the cleanup round that followed v2.3.0).

The owner asked for "another optimization pass, look at the GUI as well". They chose:
- all three areas: speed and resources, GUI polish, code cleanup;
- **fix, then report**: fix what is clearly better and safe, with tests and before/after evidence, and list bigger look or behaviour changes for the owner to decide;
- **thorough**: parallel reviews, each finding checked before fixing.

## How the review was done

- Four independent reviewers, each with its own area. None changed the repository.
  1. **GUI (G-*):** the connection screen, Client Settings, the error overlay and the dialogs. It took screenshots at several window sizes, scale factors and languages.
  2. **Web-side JavaScript (J-*):** the files in `native/`, with a count of web-channel messages.
  3. **Native code (N-*):** C++ speed and resource use. It ran the real app under Xvfb with strace, a test file and repeated play/stop.
  4. **Build and packaging (PB-*):** it downloaded the v2.3.0 ZIP and a CI AppImage and measured what they contain, and read CI step timings.
- I checked every finding before fixing it, by reading the code and by reproducing where possible. Several findings changed on checking; see "Corrected while checking".
- Where a fix has a test, the test was run against the old code and failed, then against the new code and passed.

## Measured results

| What | Before | After | How measured |
| --- | --- | --- | --- |
| Launching the app while it already runs | 210–218 ms | 132–142 ms | Same machine and script (`second.sh`), 4 runs each; the old binary was built from `6304e1f` |
| Translation table loaded by the start page | 38.7 KB | 19.4 KB | File size |
| Resources compiled into the app | | 172 KB smaller | Unused sounds, test media, splash images |
| Item metadata sent per playback start (Linux) | Whole Jellyfin item | 12 fields | `test_input_plugin_js` |
| Player notifications on Windows and macOS | ~10 kinds, several per second | Playback state and stop only | `test_input_plugin_js` |
| Update download progress messages | One per network chunk | At most 4 per second | Code |
| MPRIS wake-ups during playback | 2 per second (empty timer) | 0 | Code |

## Findings and status

**Fixed** means fixed in this pass. **Left** means checked and deliberately not changed, with the reason. **Owner** means it is a look, behaviour or packaging choice listed under "For the owner to decide".

### GUI

| ID | What | Status |
| --- | --- | --- |
| G-1 | The Updates buttons never hid: Jellyfin's `.emby-button{display:inline-flex}` overrides `hidden`. | Fixed (`f2ed293`). The smoke test fails on the old code (all 3 buttons shown) and passes on the new. |
| G-2 | Changing any setting rebuilt the whole dialog, so keyboard and remote users lost their place. | Fixed: controls update in place, and the dialog rebuilds only when the descriptions change; focus is restored by key. The smoke test toggles a checkbox and checks focus stays. |
| G-3 | No Escape, no focus handling, no dialog role, no back button. | Fixed: Escape, GoBack and BrowserBack close it; Tab stays inside; focus starts on the first control and returns to the opener; `role=dialog`, `aria-modal`, a back arrow. The smoke test checks Escape. |
| G-4 | Buttons on the connection screen had no focus ring (`outline:none`). | Fixed (`a17eeda`): `:focus-visible` ring. |
| G-5 | Contrast: the error red `#cb272a` on near-black (3.5:1), the placeholder at 30% white, and the input border invisible at rest. | Fixed: `#ff6b6b` (6.86:1), 50% white, a `#555` border. The brand-blue Connect button is **Owner**. |
| G-6 | Short windows clipped the logo and form. | Fixed: the page scrolls, and the logo is at most 22% of the height (checked at 640×400). |
| G-7 | Half translated: the error message was English only. | Fixed: it uses jellyfin-web's `MessageUnableToConnectToServer`, and the page language is set. "Cancel" and "Connecting to" have no jellyfin-web string and stay English. |
| G-8 | The error text sat against the button, and the address was shown twice. | Fixed: spacing added; the message no longer repeats the address in the box. |
| G-9 | Settings dialog look. | Partly fixed: header and back arrow, help under each setting. The checkbox style is **Owner**. |
| G-10 | Help text was in mouse-only tooltips. | Fixed: shown under each setting, linked with `aria-describedby`. Long help texts are **Owner**. |
| G-11 | The page-load error overlay: no wrapping, poor wording, not keyboard-usable, never hidden. | Fixed (`a55a4b3`), and **worse than reported**: it was at z 5 under the web view (z 100), so it was never visible at all. Now a panel above the page with Reload and Change server buttons. It hides on the next successful load and is not shown for aborted loads (ERR_ABORTED). New smoke scenario `loadfail`; screenshot checked. |
| G-12 | The fatal-error dialog ran sentences together and mentioned Reset when it was not offered. | Fixed. |
| G-13 | No sign of life when a server is slow. | Fixed: after 10 s, "Still trying. The server may be slow to answer, or the address may be wrong." |
| G-14 | Dialog wording; the update question stayed above every program. | Fixed: plainer wording and sentence case. The update question is tied to the app window (stays on top of everything only if that window is not found). "Skip this version" is **Owner**. |
| G-15 | Connection screen accessibility: no `lang`, no logo alt text, no label for the address, status not announced, missing `</body>`. | Fixed. |

### Web-side JavaScript

| ID | What | Status |
| --- | --- | --- |
| J-1 | Settings dialog leaks (handlers, `<style>`, update listener) and the focus loss. | Fixed with G-2 (`f2ed293`). |
| J-2 | On Windows and macOS, nothing listens to most player notifications (only MPRIS does), yet each crossed the web channel. | Fixed (`6304e1f`): a `systemMediaControls` flag; without it, only playback state and stop are sent, which power management needs. Checked that macOS media keys and the Windows taskbar use mpv's own signals. |
| J-3 | The rate was sent 3 times per start, plus a rate of 0 on pause and seek that MPRIS ignores. | Fixed: no rate 0; the players no longer report it themselves (the app echoes `playbackRateChanged`); the audio player sets it once per track. |
| J-4 | The video player listened to 7 app signals only to log them; one logged the whole item. | Fixed: removed. |
| J-5 | Fullscreen changes reached the player twice; `destroy()` used `window.playbackManager`, which may not exist. | Fixed. |
| J-6 | A 1 s timer polled the length. | Fixed: checked on timeupdate, sent only on change. |
| J-7 | `notifyMetadata` sent the whole Jellyfin item. | Fixed: the 12 fields MPRIS reads. |
| J-8 | The connectivity check polled for the web channel, and Cancel did nothing while it waited. | Fixed: it waits on `apiPromise` with a 5 s limit and the abort is set up first. |
| J-9 | `setSubtitleDelay(0)` sent on every subtitle change; `stop()` sent twice. | Subtitle reset fixed (sent only when not already 0). Double stop **Left**: `removeMediaDialog` is also the error path's stop, and a second stop on an idle player is harmless. |
| J-10 | The cursor visibility was sent on every body class change. | Fixed: only when the idle state changes. The first change after a reload always syncs. |
| J-11 | Dead code. | Fixed: duplicate feature name, a sessionStorage key nothing writes, an unused argument. About 20 player methods duplicated between the audio and video players are **Left**: merging them is a refactor with no user-visible gain. The audio player's empty `getDeviceProfile` is **Left** (Jellyfin Web asks; empty means "use the default"). |
| J-12 | The translation table carried 8 keys for 93 languages. | Fixed: 4 keys, 69 languages (38.7 → 19.4 KB). |
| J-13 | An extra `cast.devices` call when opening Play On. | **Left**: one call per menu opening during the first seconds of discovery, and its answer decides how long to wait. |

New test: `test_input_plugin_js` (6 checks). Against the old `inputPlugin.js`, 5 fail.

### Native code

| ID | What | Status |
| --- | --- | --- |
| N-1 | A throwaway mpv instance started on every Linux start to read `hwdec-interop`. | Fixed (`8637597`). Checked with a ctypes probe: libmpv 0.37 has no such property (returns NULL), so the probe never changed anything. |
| N-2 | The single-instance check ran after Chromium had started. | Fixed: 210–218 ms → 132–142 ms for a second launch. |
| N-3 | MPRIS: an empty 500 ms timer and unused slots. | Fixed: the timer and 10 slots removed (about 230 lines). |
| N-4 | Memory grows over the first 5 play/stop cycles, then flattens (322 → 422 MB with software GL). | **Left**: not a leak; `malloc_trim` after stop would return about 25 MB but is glibc-only tuning. |
| N-5 | 8% of a core at idle on the start page with software rendering: the caret blinks. | **Left**: no native cause. The `layer.enabled` workaround on the web view costs one window-sized buffer; scoping it is **Owner** (it fixes a black screen after unminimize). |
| N-6 | Play/pause makes blocking D-Bus calls (screensaver inhibit) on the GUI thread. | **Left for a later round**: making it asynchronous needs careful cookie handling; it is only slow if the screensaver service hangs. |
| N-7 | Update download progress sent per network chunk; the installer hashed on the GUI thread. | Progress fixed (at most 4 a second, last value always sent). Hashing **Left**: about 0.2–0.5 s once per update, in a state where the page shows "Verifying". |
| N-8 | Cast discovery never stops once the Play On menu is opened. | **Left for a later round**: needs an idle timeout that does not race a session being resumed. |
| N-9 | The default log level is debug, with a flush per line; `api_key=` scanned twice. | Double scan fixed. The default level is **Owner** (less detail in logs users send). |
| N-10 | Two event filters did work for every event. | Fixed: both check the event type first. |
| N-11 | Resizing the window queued a save per width, height, x and y change, each logging 2–3 lines. | Fixed: one queued save of each kind at a time, one log line per save. |
| N-12 | Small start-up items (debug info built at start, CA bundle on the GUI thread, a second config parse). | **Left**: a few ms each. |
| N-13 | Dead code: `src/plugins/RPI_jpeg` (about 1,130 lines), `src/KonvergoPCH.h`, four `Utils` functions. | Fixed: checked with grep and a build. |

### Build, packaging and repository

| ID | What | Status |
| --- | --- | --- |
| PB-1 | The AppImage ships about 120 MB (compressed) that nothing loads: LLVM and Mesa's gallium, guile, Qt build tools, udev hwdb, Qt translations. | Fixed (`d161a68`, owner's go-ahead): `dev/appimage/trim-appdir.sh`, see [Size reductions](#size-reductions-pb-1-to-pb-4). |
| PB-2 | The installer embeds `vc_redist.x64.exe` (about 25 MB). | Fixed (`d161a68`; owner chose the app's own DLLs): no redistributable, no prompt. |
| PB-3 | The 10.2 MB DevTools resource pack ships. | Fixed (`d161a68`, owner chose to remove it): remote debugging checked to still work. |
| PB-4 | The installer's LZMA dictionary (64 MB) is too small to share data between the two libmpv builds (about 16 MB to gain). | Fixed (`d161a68`): 256 MB for release compression; checked with a dispatched build. |
| PB-5 | Two libmpv builds (baseline and x86-64-v3), 96.5 MB of the ZIP. | Benchmarked ([dev/bench](../../dev/bench/README.md#results-2026-12-12)): the x86-64-v3 build is at most about 2–3% faster in software decoding, often within noise. **Owner chose to keep both.** |
| PB-6 | The ZIP uses default deflate (about 9 MB to gain with 7-Zip). | **Owner** (CI change, slower packaging). |
| PB-7 | The Windows build is RelWithDebInfo but the PDB is thrown away. | **Owner**. |
| PB-8 | The same commit is built 2–3 times (branch, master, release). | **Owner** (CI design). |
| PB-9 | build-macos fails on most master pushes for lack of macOS runners. | **Owner**: run it weekly or on demand instead of on every push? |
| PB-10 | Downloads not cached in CI. | **Left for a later round**. |
| PB-11 | The Windows job had no time limit (a hang once took 84 minutes). | Fixed (`d1e77b0`): 30 minutes. |
| PB-12 | Unused files: sounds, test media, splash images, an AppImage wrapper script. | Fixed: deleted, with `Paths::soundsPath`. |
| PB-13 | CMake options and modules left from Plex (OpenELEC, Plex dependency server, codecs, ANGLE). | **Left for a later round**: build-system cleanup with no user gain; it needs all three platforms built. |
| PB-14 | Docs pointing to upstream (README development builds, AppStream metadata, an installer comment). | **Owner** for the AppStream metadata. |

Also fixed: `settings_description.json` had five literal tabs inside a string, which strict JSON parsers reject.

## Size reductions (PB-1 to PB-4)

Done after the pass at the owner's request ("do the AppImage and installer size reductions"), commit `d161a68`. The owner chose to use the app's own VC++ DLLs instead of the redistributable, and to remove the DevTools pack.

| Package | v2.3.0 | Now | Change |
| --- | --- | --- | --- |
| Windows installer | 187.8 MB | 160.1 MB | −27.8 MB (15%) |
| Windows ZIP | 243.2 MB | 232.9 MB | −10.3 MB (4%) |
| Linux AppImage | 407.6 MB | 280.0 MB | −127.6 MB (31%) |

Measured on CI builds of `d161a68`: the installer from a dispatched build with release compression, the AppImage from a dispatched `build-appimage` run. The installer saves less than the 50 MB estimated: the estimate assumed the xz figures for the libmpv pair, and each change was not measured on its own, so the share of each is not known.

**AppImage.** `dev/appimage/trim-appdir.sh` runs in the Dockerfile after the AppDir is assembled. It removes Mesa's LLVM stack (`libLLVM`, `libgallium`, GBM backends; the GL drivers come from the host already), Qt's build tools and developer plugins (everything in `lib/qt6` except `QtWebEngineProcess`, `plugins` and `qml`; `qmlls`, `qmllint`, `qmltooling` and `designer` plugins), Qt's own `*.qm` translations (the app loads none; Chromium's `qtwebengine_locales` stay), the DevTools pack, and other programs' files (Guile, Python, `libprotoc`, Fortran, gprofng, git, texinfo, udev's hwdb). About 403 MiB unpacked. Before and after the removal it lists every `DT_NEEDED` name no file in the AppDir provides, and fails the build if the removal adds one; removing `libicuuc` on purpose makes it fail and name its users. Libraries loaded with `dlopen` are not covered by that check, which is why the list only names things whose users are gone or never run.

Checked on the CI AppImage (extracted, run through `AppRun`, as the container has no FUSE): the smoke scenarios connect, sso, reset, updates and loadfail pass, and a 2 s H.264/AAC file plays to the end through the bundled libmpv (null audio and video output).

**Windows installer.**
- `vc_redist.x64.exe` is no longer bundled and the installer no longer asks to install it. When Windows has no VC++ runtime at least as new as the bundled one, the installer copies the bundled DLLs into the app folder (Microsoft's app-local deployment), as it already did for per-user installs and for "No" to the prompt. Trade-off: app-local DLLs are updated with the app, not by Windows Update.
- When it uses the system runtime, it now deletes VC++ DLLs an earlier install left in the app folder: Windows loads DLLs from the app folder first, so old copies would hide a newer system runtime. CI plants a broken `msvcp140_2.dll` before the upgrade test and checks it is gone (system runtime) or replaced (bundled runtime). The CI runner always has the system runtime, so only the first branch runs there.
- CI checks the Microsoft signature of each bundled DLL, instead of the redistributable's.
- No DevTools pack (installer, ZIP, and deleted on upgrade). Remote debugging still works: on the trimmed AppImage, `--remote-debugging-port` served `/json/list` and a DevTools protocol client evaluated an expression in the page. Only the built-in front end page (`/devtools/inspector.html`) is gone; `chrome://inspect`, as `dev/README.md` describes, uses the browser's own.
- Release compression (`lzma2/ultra64`) uses `LZMADictionarySize=262144` (256 MB) and `LZMAUseSeparateProcess=yes`; the CI log shows Inno using `islzma64.exe`. Installing needs about 256 MB of memory for decompression. Branch pushes keep `lzma2/fast`.

## Corrected while checking

- **G-11** was worse than reported: the error overlay could never be seen (z order), not only badly worded.
- **N-1**: the review said the player uses `hwdec=auto-copy`. That is only one of the hardware-decoding choices; "enabled" uses zero-copy decoding. Removing the probe still changes nothing, because the probe never worked.
- **J-3**: the reviewer counted 3 rate messages per start. There was also a 4th path (the native echo becomes a `ratechange` event), which is why the players' own reports were safe to drop.
- **Settings harness**: the GUI reviewer's static harness does not include Jellyfin's `.emby-button` rule, so it cannot show G-1. The smoke test in the real app is the evidence for that fix.

## For the owner to decide

Ordered by expected value.

1. ~~Trim the AppImage (PB-1)~~ and 2. ~~smaller Windows installer (PB-2, PB-3, PB-4)~~: done, see [Size reductions](#size-reductions-pb-1-to-pb-4). Still worth a check on a real Linux desktop (video playback with the host's GPU drivers) before the next release.
3. ~~One libmpv build (PB-5)~~: benchmarked; the x86-64-v3 build gains at most about 2–3% in software decoding. The owner chose to keep both builds. Results in [dev/bench](../../dev/bench/README.md#results-2026-12-12).
4. **macOS CI (PB-9):** run it weekly or on demand, so master pushes stop showing a red X for missing runners.
5. **Connect button colour (G-5):** white text on Jellyfin blue `#00a4dc` is 2.86:1, below the 4.5:1 guideline. A darker blue such as `#007aa3` (4.87:1) would pass but no longer match Jellyfin's brand colour.
6. **Long help texts (G-10):** now that help is always visible, a few texts (AV Sync Mode, Subtitle overrides) are long paragraphs. They could be shortened.
7. **"Skip this version" in the update pop-up (G-14).**
8. **Default log level (N-9):** `info` instead of `debug` means smaller logs, but less detail in logs users send.
9. **Checkbox style in Client Settings (G-9):** plain browser checkboxes, not Jellyfin's style.

## Tests

- All 10 tests pass locally (`ctest`: 7 C++ tests, 2 JavaScript tests, the smoke test with 5 scenarios: connect, sso, reset, updates, loadfail).
- Windows CI on the branch: see the roadmap progress log.
- Before/after screenshots and timing scripts are in the session scratch folder, not the repository.
