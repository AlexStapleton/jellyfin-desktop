# Native bridge inventory (SEC-1)

Baseline source revision `7093013`. This is a caller inventory and proposed policy. The current app has a shared WebChannel. Since 2026-12-28 only trusted pages are connected to it (`PageTrust`, below). Separate, smaller interfaces for the bundled pages and the server have yet to be implemented.

**Implemented on the working branch (2026-12-10):**

| Change | Commit | Effect |
| --- | --- | --- |
| Script and crash commands moved to native input dispatch | `3e92df9` | `runUserScript` and `crashApp` are no longer invokable from pages. `InputComponent::executeActions` is removed. `mpvVideoPlayer.js` calls `window.toggleFullscreen()` instead. |
| Page-fetch method removed | `de05ae1` | `fetchPageForCSPWorkaround`, its `pageContentReady` signal, `jmpFetchPage`, and the QML navigation handler are removed. |
| Display, power, and taskbar kept native | `ba5fc0b` | These components return `false` from `componentExport()` and are no longer published on the WebChannel. |
| Security fixes from the 2026-12-11 review | see [the review](../reviews/2026-12-11-full-review.md) | `player.userCommand` and the settings host commands are private slots (input maps still reach them; the page can't). `settings.setValue` only accepts visible settings plus `main.userWebClient` (http/https only); `setValues`, `removeValue`, `resetToDefault` and `resetToDefaultAll` are native-only. `system.openExternalUrl` opens only http(s) links with a host and `mailto:`. `system.debugInformation` and `networkAddresses` are native-only. Custom mpv options that run programs, load scripts or write files are ignored. The page's User-Agent is passed to mpv length-quoted. In `webview.qml`, a clicked link to a different origin opens in the system browser instead of replacing the page, and new-window requests open the requested URL. New `window.showServerSelection()` replaces the broken file: navigation behind "Reset Saved Server". |
| Native objects for trusted pages only (2026-12-28) | `PageTrust`, `webview.qml` | See [Which pages are connected](#which-pages-are-connected). |
| Cast sender component added | `da94ad4` | New exported `cast` object for [desktopCastPlayer.js](../../native/desktopCastPlayer.js). Its methods are listed in the table below. |

`test_systemcomponent` asserts that the removed methods are absent, that `window.toggleFullscreen()` remains a slot, that the native-only methods above are not published, and which link schemes and custom mpv options are allowed. `test_settings` covers which settings the page may change. `test_cast` covers the `cast` component's input checks. The upstream changes merged through `1539cc8` add no WebChannel methods. Windows pointer-device reporting uses Chromium flags in `main.cpp`.

## Which pages are connected

[PageTrust](../../src/ui/PageTrust.h) decides; [webview.qml](../../src/ui/webview.qml) applies it. Trusted are the bundled pages (`qrc:`) and every page on the origin (scheme, host, port) of the user's server: the address the bundled chooser goes to. A redirect of that first request changes it only from HTTP to HTTPS on the same host. A web address set as `path.startupurl_desktop` counts as the server. Everything else gets neither the native objects nor the native shell script, which is limited with `@include` lines.

Decisions, with what was measured in Qt 6.9.3:

- **Swap the channel, don't remove it.** Untrusted pages get a second, empty `WebChannel`. Without any channel, a page has no `qt.webChannelTransport` when its first scripts run, and the server's page could not connect after a sign-in on another site.
- **Disconnect early, connect late.** `urlChanged` comes after the new page's first messages: with the swap only there, another site that asked at once still got all objects. So `onNavigationRequested` disconnects before it accepts a navigation (or redirect) to another site. The old page keeps running until the new one is in place, so the objects are connected again only then, not when the way back starts. `createApi()` in the native shell script asks again until they are there.
- **A navigation that never completes** (HTTP 204, a download, an abort) connects the page that stayed. Calls and signals work again without a reload.
- **Frames** never had access: Qt gives the channel to the main frame only.
- **Not covered:** every page on the server's origin is trusted, whatever its path, so another application behind the same host name and port is too. When the app itself opens the chooser while another site is shown and still loading, that site could be connected for the moment until the chooser replaces it.

The smoke scenario `bridge` checks this with a page on another site that keeps asking for the objects. `test_pagetrust` covers the rules.

## Entrypoints

- `main.cpp` obtains the channel from [webview.qml](../../src/ui/webview.qml) and passes it to [ComponentManager.cpp](../../src/core/ComponentManager.cpp). The manager registers whole QObjects selected by `componentExport()`. QML context properties are a separate call path. An invokable used exclusively by trusted QML may still be published by the current whole-object channel.
- `webview.qml` injects the combined script at document creation in the main JavaScript world. [nativeshell.js](../../native/nativeshell.js) builds `window.api` from the channel and exposes the native plugin contract to Jellyfin Web. Test both bundled and server documents after changes to registration or injection timing.
- [find-webclient.js](../../native/find-webclient.js) and [connectivityHelper.js](../../native/connectivityHelper.js) perform connect, cancel, and page routing through `system`. A successful connectivity probe resolves the server URL. Navigation and the WebChannel need an authoritative native record of the approved destination before access is enabled.

## Proposed capabilities by caller

| Object | Protocol used by bundled or server code | Proposed exposure |
| --- | --- | --- |
| `system` | Connection lifecycle and signals, startup handoff, update notification, trusted external links, application exit, and Web startup acknowledgment | A limited connection interface on the bundled page. A separate selected-server interface for the native shell, updates, approved external links, and Web readiness. Keep script execution, deliberate crash, native diagnostics, and raw script retrieval off both page interfaces. |
| `settings` | Settings schema and value reads, updates, settings change signals, and bootstrap connection state | Separate connection state from preferences. Allow the selected-server UI to write only settings needed by the supported UI. Credentials and transport trust settings need a separate native path. |
| `player` | `load`, seek, stop, pause, play, tracks, volume, playback rate, video geometry, player events, and session notifications from the mpv plugins | Selected-server interface. Preserve the existing method argument and callback contracts. Keep generic mpv commands and configuration slots internal. Review permitted media and subtitle sources separately so legitimate server-provided streams keep working. |
| `input` | Input and media-control signals, plus fullscreen toggle from `mpvVideoPlayer.js` | Selected-server interface with explicit fullscreen rather than the general host-command dispatcher. Preserve native keyboard and mapped input through native dispatch. |
| `window` | Cursor visibility from `nativeshell.js`. Fullscreen and related state also used by native QML | Selected-server cursor support where needed. Keep window and tray lifecycle methods in QML or native code unless a current page caller needs them. |
| `cast` | `startDiscovery`, `stopDiscovery`, `refresh`, `devices` (id, name, model only), `connectDevice(deviceId, appId)`, `resumeSession(deviceId, appId, sessionId)`, `sendMessage(json)`, `setVolume`, `setMuted`, `endSession(stopApp)`, `sessionState` (adds whether Desktop launched the receiver app, app id and session id). Signals: `devicesChanged`, `sessionStateChanged`, `messageReceived`, `receiverVolumeChanged`. Used by `desktopCastPlayer.js`. | Selected-server interface. Already narrow: connections only to devices found by native discovery (`resumeSession` only joins a session already running and never launches an app), app ids must be eight hex digits, messages must be JSON objects and go only to `urn:x-cast:com.connectsdk`, and receiver addresses never reach the page. The messages carry the user's server address and access token to the receiver, exactly as Jellyfin Web does in Chrome. |
| `display`, `power`, `taskbar`, optional `oesystem` | No direct callers found in the bundled JavaScript for the exported objects. Native IPC and Qt signals have their own paths. | Keep native until a supported page caller is demonstrated. `mpris` is already excluded from WebChannel registration. |

Screen rendering, login, mpv audio and video, playback events, settings persistence, and keyboard shortcuts are compatibility requirements when introducing page-specific interfaces.

## Input dispatch and teardown

[InputComponent.cpp](../../src/input/InputComponent.cpp) maps input events into host actions. At the baseline it also exposed the general `executeActions` method to JavaScript, so changing `SystemComponent` alone would have left a second route to registered host commands. `3e92df9` removes that method. Native-only commands (`script`, `crash!`) run in native dispatch and are never forwarded to the page. Other mapped actions are still forwarded to the page through `hostInput`, as at the baseline. Preserve locally mapped script actions behind a native-only path and replace the one bundled JavaScript caller of the general dispatcher with an explicit fullscreen capability. Cover mapped presses, releases, short and long actions, and repeat behavior when validating the change.

The native origin policy binds the selected server to its parsed scheme, host, and port (done, see above). Keep the requested server base path for connection and playback. Reject unrelated top-level pages and revoke a page's access as navigation or server selection changes. Verify that callbacks from an older connection cannot restore access after cancellation or a profile switch. Keep TLS and certificate decisions native.

Before introducing the complete allowlist, record a real server sign-in and playback baseline on both supported server versions. Afterward use benign local pages and ordinary application actions to verify capability availability, with a separate Windows test of profile switching and reverse-proxy paths.
