# Native bridge and certificate trust

## SEC-1 — Document the bridge contract

**Can start before the Windows artifact.** Trace [ComponentManager.cpp](../../src/core/ComponentManager.cpp), [webview.qml](../../src/ui/webview.qml), [nativeshell.js](../../native/nativeshell.js), and the bundled connection script.

- List the exported objects and methods, their callers, which page needs them, and their effect. Distinguish connection-screen permissions, selected-server permissions, and operations that only need a native entry point. Trace script shortcuts through the input command registration in [SystemComponent.cpp](../../src/system/SystemComponent.cpp).
- **Done:** The task records a proposed allowlist, including the login, server-switch, settings, and playback methods needed for SEC-2. CAST-2 can use this contract to evaluate integration options.

## SEC-2 — Enforce page-specific bridge access

**Needs:** SEC-1 and SRV-2 connection results. Integrate at the QML view, native WebChannel registration, and the selected-server connection state.

- Preserve script shortcuts through a native-only entry point. Expose only the methods required by each page. Bind trust to the approved server's scheme, host, and port, using parsed URLs and preserving supported reverse-proxy paths. Apply the policy at navigation and native dispatch boundaries. Clear privileged access on server switch or untrusted navigation, including redirects.
- Keep the bundled connection route usable while a server is being added. Verify that views outside the policy lack privileged access with a benign local test page. Include navigation away and back, profile changes, and failed or cancelled connection attempts.
- **Done:** Intended pages retain needed capabilities, unrelated pages have no privileged bridge, and SRV-2 sign-in, settings, and playback checks pass on both server versions. Document the resulting contract for CAST-3.

## SEC-3 — Review TLS and mixed content

**Needs:** SEC-1 and SRV-2 HTTPS baseline. Coordinate changes to QML navigation and connection state with SEC-2.

- Compare native network checks and WebEngine verification. Review [certificate PR #1254](https://github.com/jellyfin/jellyfin-desktop/pull/1254) and decide whether to adapt its per-server CA design. Document how narrowly trust is scoped, how a user removes it, and how existing settings are handled. Review mixed-content defaults against supported playback behavior.
- **Done:** Verify regular HTTPS, an explicitly trusted test CA, rejection of an untrusted or mismatched certificate, and trust removal. Confirm that trust for one server does not change another server. Re-run the affected SRV-2 rows.
