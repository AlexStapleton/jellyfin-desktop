# Chromecast integration options

**Status (2026-12-10):** A native sender is implemented in `da94ad4` (the Windows-native adapter option below). It passes unit tests and an end-to-end run against a fake receiver and a real Jellyfin 12.4 server, and the owner cast to Loft TV with release `v2.1.0-pre2-fork.1` on Windows. Den TV still stalls at **Ready to Cast** with the probe, and the receiver checks that locate that failure have not been run yet. A real receiver can show the same stall with the Desktop sender, because the cause is on the receiver-to-server side.

Jellyfin Web loads Google's sender SDK and waits for the host's Cast capability. Desktop embeds Qt WebEngine, which has no Cast sender; until `da94ad4` Desktop had none either. Advertising the Chromecast feature in the native shell would change feature detection without implementing discovery, a session, or playback. [Jellyfin Web Cast plugin](https://github.com/jellyfin/jellyfin-web/tree/release-10.11.z/src/plugins/chromecastPlayer)

| Option | Role | First evidence needed |
| --- | --- | --- |
| Chrome and Jellyfin Web | User can start casting from the same server in a supported sender while the fork develops native support. Useful as a baseline and potential handoff. | Confirm Chrome discovers the receiver, then confirm Jellyfin Web lists it and can play the fixture. These are distinct observations. |
| A Google-supported sender embedded in Desktop | Best fit for reusing Jellyfin Web's sender behavior if a supported Windows embedding exists. | Confirm official support, distribution terms, and the actual browser capability in the chosen runtime. The Chrome reference app demonstrates a browser sender. It does not demonstrate that Qt WebEngine supplies the required host features. |
| A Windows-native Cast adapter | Can provide a sender independent of Qt WebEngine. Public implementations can help evaluate protocol and deployment requirements. | Verify discovery and session lifecycle against the Jellyfin receiver, support for the existing application identity and messages, dependencies and redistribution, and compatibility with the native bridge policy. |

[Google Chrome sender reference](https://github.com/googlecast/CastVideos-chrome) · [Jellyfin receiver](https://github.com/jellyfin/jellyfin-chromecast) · [PyChromecast, MIT](https://github.com/home-assistant-libs/pychromecast) · [go-chromecast, Apache-2.0](https://github.com/vishen/go-chromecast)

## Proof to run before choosing an implementation

1. On the same Windows PC and receiver network, record the Desktop target list and use the standalone probe to test discovery. Record the Chrome browser and Jellyfin Web target lists when Chrome is available. [Probe instructions](https://github.com/AlexStapleton/jellyfin-desktop/tree/master/dev/cast)
2. Use the probe with a disposable account and one authorized receiver. Verify discovery, start the Jellyfin receiver session, play a known-good H.264/AAC title, and stop. Record receiver reachability of the server address. A generic video cast does not establish that Jellyfin auth, playback reporting, or its receiver work.
3. Verify that ending the Cast session restores local playback. Check failures for receiver loss, unreachable server, and logout or server switch. Keep Cast control messages, test credentials, and tokens out of diagnostic output.
4. Record the Windows dependency footprint, licensing review, and user flow. Use the results to decide whether to implement a native adapter or keep a browser handoff.

Jellyfin Web's Cast message includes session and server details so the receiver can stream from the server. The fixture's loopback URL works for a client on that machine. Use a separate receiver-reachable fixture for CAST-1 and CAST-2. Full native integration needs the reviewed [bridge contract](bridge-inventory.md).

## Ready to Cast with no playback

The probe discovered Den TV and obtained the Jellyfin receiver's custom namespace after launch. In the recorded retest it wrote `Identify` and `PlayNow`, then timed out. A successful socket write establishes transport to the device up to that point. Chromium's sender ACK also follows a successful app-message submission, before any Jellyfin playback event. [Chromium sender](https://github.com/chromium/chromium/blob/main/chrome/browser/media/router/providers/cast/cast_session_client_impl.cc#L203-L210)

Jellyfin Web sends `JSON.stringify(message)` through its SDK. Chromium copies that string directly into the UTF-8 payload of the Cast frame. PyChromecast serializes the argument passed to it, so the probe must pass an object to produce one JSON document. `c4c56ad` instead passed an already encoded string, which emitted a quoted JSON document. `fb20830` corrects that difference and verifies the encoded Cast frame against the receiver namespace and transport ID. The original probe also sent an object and stalled. Chromium also sets a top-level virtual `connType` on `CONNECT`, which the pinned PyChromecast version omits. No receiver evidence yet ties that difference to the stall. [Jellyfin Web sender](https://github.com/jellyfin/jellyfin-web/blob/master/src/plugins/chromecastPlayer/plugin.js#L379-L383) · [Chromium payload and connection encoding](https://github.com/chromium/chromium/blob/main/components/media_router/common/providers/cast/channel/cast_message_util.cc)

There are separate playback paths. Google's reference sender submits a standard media `LOAD` with a playable URL. Jellyfin Web submits `PlayNow` to `urn:x-cast:com.connectsdk`. The official Jellyfin receiver authenticates to the user's server, looks up the item, negotiates `PlaybackInfo`, and issues its own CAF `LOAD`. The receiver reports `playbackstart` when the player reaches `PLAYING`. In stable v1.3.2, the initial item request has no local error handler and happens before the receiver sets **Loading**. A failed request there can leave a sender waiting with the TV on **Ready to Cast**. [Google reference sender](https://github.com/googlecast/CastVideos-chrome/blob/master/CastVideos.js#L642-L655) · [Stable item lookup](https://github.com/jellyfin/jellyfin-chromecast/blob/v1.3.2/src/components/maincontroller.ts#L634-L645) · [Stable playback manager](https://github.com/jellyfin/jellyfin-chromecast/blob/v1.3.2/src/components/playbackManager.ts)

Correlate the receiver attempt with server or reverse-proxy access logs. Keep only timestamps, methods, paths without query strings, and statuses. The probe's own title search uses the `/Items` list endpoint, while the receiver's item lookup uses `/Items/<id>`. Record the receiver's `OPTIONS`, `GET /Items/<id>`, `POST /Items/<id>/PlaybackInfo`, and media request if present. A successful laptop-side preflight checks the proxy's CORS response from that laptop. It cannot verify the TV's DNS, TLS, or server reachability. The public sample test checks the standard Cast media path without using a Jellyfin session.

### Receiver start sequence (stable v1.3.2, verified in source)

1. The receiver's custom message listener parses the message (string or object) and checks for `command`, `serverAddress`, and `accessToken`. It reports `type: error` only when one is missing.
2. `JellyfinApi.setServerInfo` creates an SDK client for `serverAddress` with the sender's token. The receiver's device ID is `btoa(receiverName)` after it removes non-word characters, so it stays the same for one TV across runs.
3. `reportDeviceCapabilities` runs without being awaited. It first measures bandwidth with `GET /Playback/BitrateTest` (doubling from 500 kB up to 10 MB until a download takes over 2 seconds), unless the sender sent `maxBitrate`. Then it posts `Sessions/Capabilities/Full`. Jellyfin creates a session only for this report and for playback state reports. Item and PlaybackInfo requests do not create one.
4. `PlayNow` calls `translateItems`. A single movie needs no server call at this step. An episode reads the user and the series.
5. `playItem` calls `onStopPlayerBeforePlaybackDone`, which requests `GET /Items/<id>` with no error handler. Then `playItemInternal` sets **Loading**, measures bitrate unless `maxBitrate` was sent, posts `PlaybackInfo`, and issues the CAF `LOAD`.

Steps 3 and 5 run concurrently against the same server address. If step 5 fails, nothing reaches the sender and the screen stays on **Ready to Cast**. A failure in step 3 alone does not stop playback, but an address or certificate the TV cannot use breaks both steps. The Jellyfin server accepts the shared token from a different device: `AuthorizationContext` keeps the token's stored device information for clients named `Chromecast`. A non-admin user's `GET /Sessions` returns that user's sessions, including the receiver's, so the probe can see from the PC whether step 3 completed. A missing session means the bitrate test or the capability report failed, which in practice means the TV could not reach or trust the server.

Cast receivers use the device's built-in public root store and do not fetch missing intermediate certificates. A server that works in a browser on the PC can still fail on the TV when it uses a private CA, a self-signed certificate, or an incomplete chain. The same applies to addresses that only the PC can reach, such as VPN (CGNAT `100.64.0.0/10`) or `.local` names. The probe checks these from the PC and prints only categories, never the address.

## Native sender in Desktop (implemented)

Desktop now implements the sender itself, because Qt WebEngine cannot provide `chrome.cast`. It speaks the same receiver protocol as Jellyfin Web, so it uses the same official Jellyfin receiver app and server behavior. No Google SDK, no new library, and no new license are involved: the code uses Qt Network only.

| Layer | File | Responsibility |
| --- | --- | --- |
| Discovery | [CastDiscovery.cpp](../../src/cast/CastDiscovery.cpp) | A continuous mDNS querier (RFC 6762) for `_googlecast._tcp.local` on every up, multicast-capable IPv4 interface. It listens all the time and queries after a random 20–120 ms, then at 1, 2, 4… s up to 60 min, listing known answers, and refreshes each record at 80–95 % of its TTL. Opening the cast menu or a network change starts a new round. A private-port one-shot query at the start of each round covers hosts where port 5353 is taken. Keeps only Cast records: the service's `PTR`s, their `SRV` and `TXT` (`id`, `fn`, `md`), and the `A` records of their `SRV` targets. Honors TTLs (capped at 75 min) and goodbye packets. |
| Channel | [CastMessage.cpp](../../src/cast/CastMessage.cpp), [CastSession.cpp](../../src/cast/CastSession.cpp) | TLS to the device without certificate verification (Cast devices use Google's device CA; every sender does this). Length-prefixed protobuf frames, capped at 64 KiB. `CONNECT` with PyChromecast's sender description, the one that launched on Den TV. `PING` every 5 s, session ends after 30 s of silence. Joins the app if it is already running, else sends one `LAUNCH`. Ends on `LAUNCH_ERROR`, `CLOSE`, the app disappearing, or a new transport (another sender relaunched it). 30 s start timeout. A rejoin session never launches: it joins only the same `sessionId`. |
| Bridge | [CastComponent.cpp](../../src/cast/CastComponent.cpp) | Exported as `window.api.cast`. Rejoins the session after a lost connection, and on request after a restart. See the [bridge inventory](bridge-inventory.md). |
| Web player | [desktopCastPlayer.js](../../native/desktopCastPlayer.js) | A Jellyfin Web media player named `Chromecast` (Web's own is `Google Cast`, so both load). Each discovered receiver is a **Play On** target. Messages, item stubs, commands, and receiver events follow [Web's chromecastPlayer](https://github.com/jellyfin/jellyfin-web/blob/master/src/plugins/chromecastPlayer/plugin.js). |

**Decisions**

- **Receiver app:** the signed-in user's `CastReceiverId` setting, the same one Web uses; `F007D354` (Stable) if the server does not provide it. The bridge only accepts eight hexadecimal digits. The setting is fetched when the **Play On** menu opens, so choosing a TV does not wait for the server.
- **What the page can do:** list discovered devices (id, name, model; no addresses), connect to a discovered id, send a JSON object on `urn:x-cast:com.connectsdk`, set receiver volume or mute, and end the session. It cannot choose a host, port, or namespace.
- **Discovery starts on first use** of the **Play On** menu, not at launch, so the Windows firewall prompt for mDNS appears when the user is trying to cast. In the first 3 s after discovery starts, the menu waits until no new receiver has appeared for 300 ms, at most 2.5 s, so every TV that answers the first query is listed; after that it shows the known list at once. It also starts at launch when there is a session to rejoin. **Once started, it never stops** while Desktop runs: it keeps listening, so receivers that start up later are found from their own announcements, and known receivers are refreshed before they expire. Queries back off to once an hour, as RFC 6762 requires; each menu open and each network change starts again at 1 s. Nothing runs on a fixed tick: a timer fires when the first record expires (a goodbye one second after it arrives), and network interfaces are checked every 30 s and on each menu open. Only interfaces with an IPv4 address are queried.
- **Answers to the one-shot query** carry TTLs of at most 10 s (RFC 6762 §6.7). Desktop keeps them for at least 120 s and refreshes them like other records, so a TV seen only that way does not drop out of the list. When port 5353 is unavailable, every query is a one-shot query.
- **Reconnect after a lost connection.** A dropped connection, socket error or 30 s of silence leaves the TV app running, so Desktop rejoins the same session. State `reconnecting`, attempts at 1, 2, 4… s up to 30 s apart, give up after 10 minutes. A rejoin counts only once it has held for 60 s: a receiver that drops again sooner stays in the first 10-minute window, so one that drops after every rejoin is not retried forever. Meanwhile the Chromecast player stays active and keeps its playback state. After the rejoin it becomes the active player again only if it was active at the loss and the user did not choose another player meanwhile. Desktop does not rejoin when the app closed, another sender replaced the session, or the user disconnected; in that case the player returns to local playback with a toast.
- **Rejoin after a restart.** The connected session (device id, receiver app, session id, server) is saved in the page's local storage, so it is kept per Desktop profile. At launch, after sign-in to the same server, Desktop looks for that device for up to 30 s and joins the session only if it is still running, then makes itself the active player and sends `Identify`, as Web's Chromecast player does on auto-join. A failed rejoin is silent. The saved session is cleared whenever the session ends.
- **Page reload while casting.** The native session outlives the page (host reload, error page, server selection). The reloaded player first asks the native side for its session; if it is connected or reconnecting, the player takes it over and, once signed in to the same server, becomes the active player and sends `Identify`. It resumes a saved session only when the native side is idle.
- **Joining a receiver that is already playing.** After a restart, a page reload or a lost connection, the TV may be in the middle of an item. The Jellyfin receiver answers `Identify` with a `playbackstop` message that carries the current item and position ([`IdentifyHandler`](https://github.com/jellyfin/jellyfin-chromecast/blob/master/src/components/commandHandler.ts)); it uses that type for "here is my state", not for an end of playback. For 10 s after `Identify`, the player reads a `playbackstop` as that answer: a new item is announced to Web with `playbackstart` (so the now playing bar, the remote control screen and the controls work), and the same item as before with `timeupdate`. A `playbackstart` from the receiver ends that window, so a real stop is still a stop. A `playbackprogress` with an item, while the player knows of none, also starts it (the answer was lost, or another sender started playback). When the receiver sends only the item id, the title, images and streams are read from the server once and kept through later reports.
- **Receiver app readiness.** A receiver can list the launched app before the app has registered `urn:x-cast:com.connectsdk`, and drops messages sent before then. Desktop connects to the app's transport at once but reports the session connected only when the app lists the namespace, asking for status once a second meanwhile (within the 30 s start timeout). A receiver that sends no namespace list is taken as ready.
- **Server address:** like Web, a `localhost` server address is replaced by the server's `LocalAddress`, because the receiver cannot reach the PC's loopback.
- **Disconnect:** **Disconnect** asks whether to end the session (`EndSession` is advertised). **Yes** stops playback and, a second later, closes the receiver app, unless the user has picked another receiver by then; **No** leaves the TV app running, as Chrome does. Losing the receiver returns Web to local playback and shows a toast.
- **Not sent:** Web also sends the user's subtitle appearance. Native plugins cannot read Web's user settings, so the receiver uses its defaults. Burn-in and the Chromecast bitrate limit are sent.
- **One session at a time.** Choosing another receiver drops the previous connection and leaves its app running. The web player reports the previous receiver's item as stopped when the switch starts, and stays the active player until the new receiver connects; if that fails, it returns to local playback with a toast, as for a lost receiver.

**Validation (2026-12-10, Linux, Qt 6.9.3)**

- `test_cast` at first (`da94ad4`): 27 checks as QtTest counts them (17 test functions, 8 app-id rows, and the init and cleanup functions). Frame encoding and splitting, oversized and binary frames, mDNS queries and responses, TTL expiry, goodbye packets, compression loops, and sessions against an in-process TLS receiver: launch and relay, join a running app, launch error, app closed from the TV, and app id validation.
- [`dev/cast/smoke-cast.py`](../../dev/cast/smoke-cast.py) with [`fake_receiver.py`](../../dev/cast/fake_receiver.py) and Jellyfin 12.4 in Docker: the real app listed **Fake Cast TV - Chromecast** in Server 12's modern **Play On** menu, launched the app, sent `Identify` and `PlayNow` with every field the receiver requires, and the fake receiver fetched the movie from the relayed address with the relayed token (HTTP 200). The now playing bar followed the receiver's progress, pause reached the receiver, and **Disconnect → Yes** sent `Stop` and stopped the receiver app. The server address was `localhost`, so the `LocalAddress` substitution was exercised too.
- **Real receiver (Windows, release `v2.1.0-pre2-fork.1`):** the owner cast to Loft TV and playback worked. **Disconnect** returned the TV to its idle Chromecast screen.
- Not yet verified on a real receiver: the legacy layout of Server 10.11, seek, track changes, and network loss during playback.

**Validation of discovery and reconnect (2026-12-11, Linux, Qt 6.9.3)**

- `test_cast`, 39 checks, adds:
  - **mDNS:** goodbye kept for one second; the known-answer half-TTL rule; multipacket queries with the TC bit; refresh points at 80–97 %; one-shot answers kept; another host's query standing in for ours.
  - **Session:** join-only never launching and checking the session id; a lost connection being recoverable.
  - **Component:** reconnect after a dropped connection, with no second `LAUNCH`; resume after a restart, and a resume refused when the session has ended; disconnect while reconnecting.
- **Live mDNS** on a container network, with a zeroconf responder advertising a fake receiver and a listener logging every query:
  - First query had QU set, plus a private-port one-shot.
  - Then queries at 1, 2, 4, 8, 16 and 32 s, each listing the known receiver with its remaining TTL; once less than half the TTL was left, it was not listed and was answered afresh.
  - Opening the menu (simulated) restarted the round.
  - The receiver was found within 0.1 s and dropped within a second of its goodbye.
- **The web player's reconnect and resume logic**, run in Node with a fake native component:
  - Stays active without a toast while reconnecting, and keeps its playback state.
  - After an unrequested rejoin, becomes the active player once and sends `Identify`.
  - Saves and clears the session.
  - Waits for sign-in before resuming; a failed resume is silent.
- **Not tested:** a host where port 5353 is held exclusively (the one-shot-only path); a real receiver losing and regaining the network.

**Review fixes (2026-12-11)**

A code review of the discovery, framing, bridge and web player found the problems below. Decisions and reasons:

- **Records with different TTLs.** RFC 6762 recommends 120 s for host (`A`) records and 75 min for the rest. Our refresh query used to list the receiver's `PTR` as a known answer while it was fresh, so the responder stayed silent, the `A` record expired, and the TV left the list for up to 37 minutes. Now, while any of an instance's `SRV`, `TXT` or `A` records is missing or has half its TTL or less left, its `PTR` is left out of the known answers (so the responder sends the whole set again) and the query also asks the `SRV`, `TXT` or `A` question directly (RFC 6762 §5.2, §7.1), in case a responder does not add additional records. Such a query is not one another host's plain `PTR` query can stand in for (§7.3). The extra questions go in the first packet; the TC-bit split of known answers is unchanged.
- **Only Cast records are cached.** Every `SRV`, `TXT` and `A` record on the LAN used to be cached and to drive refresh queries. Now a packet is read in full first, then `PTR`s for `_googlecast._tcp.local` are stored, then `SRV`/`TXT` for those instances, then `A` records for hosts that a cached `SRV` points at, so the order of records inside a packet does not matter. Records nothing refers to any more (an expired `PTR`, a moved `SRV` target) are dropped. `ingest` reports whether a Cast record changed, so other services' traffic no longer triggers a publish and reschedule.
- **TTL cap: 4500 s (75 min).** RFC 6762 §10 recommends 75 min for records other than host addresses, so no well-behaved receiver sends more. A bogus day-long TTL would otherwise keep a vanished receiver listed for a day.
- **Stricter parsing.** An `SRV` record must be at least 7 bytes and its target name must end inside the record. Cast frames reject field number 0, field numbers above 2^29 − 1 (they aliased known fields after truncation to `int`), and a tenth varint byte above 1 (overflow).
- **Names.** A dot inside an instance label (`Mr. TV`) is kept escaped (`Mr\. TV`), so the label is written back into known answers as one label instead of two. Labels over 63 bytes are cut on a UTF-8 character boundary.
- **Frame reader.** It keeps a read offset and compacts the buffer once per read from the socket, instead of copying the rest of the buffer for every frame.
- **Flapping receiver.** See the reconnect decision above: the give-up deadline is kept until a rejoin has held for 60 s.
- **Switching receivers in the web player.** The native side drops the old session without an `idle`, so a failed switch used to leave the player active for the dead receiver. The player now tracks that it holds a session from `connected` until `idle`, reports the old item as stopped on the switch, and releases itself when the new receiver fails.
- **Unhandled rejections.** `Identify` on connect and `shuffle`, `instantMix`, `queue`, `queueNext` now log a failed send instead of leaving a rejected promise. `sendMessage` returns a rejected promise when there is no API client, instead of throwing in the middle of the connected handler (which left a pending pairing waiting for its 45 s timeout).

**Validation of the review fixes (2026-12-11, Linux, Qt 6.9.3)**

- `test_cast`: 52 checks (43 test functions, 8 app-id rows, init and cleanup), run three times without a failure. New:
  - **Framing:** an aliased field number, field 0 and an overflowing varint rejected; a 65 536-byte body accepted across two reads, and the largest outgoing frame sent while one byte more is refused.
  - **mDNS:** a 120 s `A` record under a 4500 s `PTR` (the `PTR` is dropped from known answers, the `A` question is asked, and an `A`-only answer keeps the receiver); other services' records ignored and not scheduling refreshes; records in reverse order; a moved `SRV` target; the TTL cap; short and overrunning `SRV` records; a dotted instance label and UTF-8 label truncation; `ingest` reporting changes.
  - **Session:** a `PING` from the receiver answered with `PONG`; 30 s of silence (shortened by a test hook) ends the session as recoverable; no message is sent before the app is connected.
  - **Component:** switching receivers, then switching to one that fails; a receiver that drops after every rejoin is given up on (with a shortened give-up window).
- Each new parsing and reconnect test was checked to fail with its fix reverted.
- **Web player:** `node --check`, and a throwaway Node script with a fake native component: switching reports `playbackstop` once, a failed switch removes the player and shows the toast, a failed startup resume stays silent, and a failed `Identify` or queue send with no API client leaves no unhandled rejection. The old player failed this script.

**Second review fixes (2026-12-11)**

A second review of the sender found the problems below, all fixed:

- **Connected before the app was ready (K-1).** See *Receiver app readiness* above. `Identify` and `PlayNow` could reach a receiver app that had not registered its namespace yet, leaving the TV at **Ready to Cast**.
- **Page reload cut off the session (K-2).** See *Page reload while casting* above. The reloaded player used to call `resumeSession`, which the native side refuses while it has a session, and then forgot the saved session.
- **Menu waits (K-3).** The menu used to return on the first `devicesChanged` (with two TVs, often only one was listed) and, with no TV, waited 2.5 s on every open.
- **Taking control back (K-4).** Every unrequested `connected` made the cast player active again, so a rejoin after a short Wi-Fi loss took playback away from local playback the user had switched to.
- **Delayed close hit the next TV (K-5).** **Disconnect → Yes** closed whatever session was current one second later, including one the user had just started on another TV.
- **Housekeeping tick (K-6)** and **duplicate queries (K-7).** See the discovery decision above. An interface without an IPv4 address could not be selected on the IPv4 socket, so the query went out twice on the previous one.
- **Receiver id round trip (K-8).** See the receiver app decision above.

**No title and no control after rejoining (2026-12-11, after v2.2.0)**

- **Report.** The owner installed v2.2.0 while a film was casting to their TV from fork.5. The new app rejoined the TV and the now playing bar appeared, but without a title, and the cast could not be controlled.
- **Cause.** See *Joining a receiver that is already playing* above. The player handled the receiver's answer to `Identify` as a real `playbackstop`, as Web's own Chromecast player does: it reported the item as stopped and cleared it. Later progress reports only sent `timeupdate`, which does not tell Web about an item. Fork.5 behaved the same; v2.2.0 was the first time the owner restarted the app during a cast. The same happened after a lost connection, so a rejoin after a Wi-Fi drop also lost control.
- **Fix.** `native/desktopCastPlayer.js`: `_identify()`, `_onDeviceState()`, and filling in item details from the server.
- **Test.** `tests/js/test_cast_player.js`, run by CTest as `test_cast_player_js` when Node.js is installed. It models the receiver's messages from its source: a restart while playing, a page reload while playing, a rejoin with the same item, a real stop after a start, a progress report with no start, and an item sent without details. With the v2.2.0 and fork.5 players, five of the six fail. With the fix, all pass. Not tested on a real TV yet.

**Validation of the second review fixes (2026-12-11, Linux, Qt 6.9.3)**

- `test_cast`: 55 checks (46 test functions, 8 app-id rows, init and cleanup). New: the app listed first without its namespace (connected only once it is listed, transport `CONNECT` sent once, status polled meanwhile, polling stops after); `expire` reporting drops and the earliest expiry, goodbyes included; the expiry timer dropping a 1 s record on time with nothing scheduled once the cache is empty. The namespace test fails with the session change reverted.
- `fake_receiver.py --namespace-delay` lists the launched app without the namespace for a while and logs app messages sent before then as `dropped early`.
- **Web player:** `node --check`, the earlier throwaway Node script, and a second one with a fake native component and playback manager: taking over a connected, reconnecting and connecting session after a reload, not taking over playback after a reload onto another server, no takeover after the user switched away before or during a loss, a delayed close skipped after picking another TV, the menu returning at once once discovery has run and waiting for a quiet period at first, and pairing without a second user lookup. Each part fails on the old player.
- **Not tested:** the interface filter (it depends on the host's adapters), and the reload takeover in the real app.

## Saying why a cast did not start (2026-12-26)

When the TV cannot reach the server, the Jellyfin receiver stays on **Ready to
cast** and sends nothing, so Desktop used to say nothing either. Desktop now
asks the server whether the TV checked in, and shows a dialog with **Try again**:

| Result | When | Dialog |
| --- | --- | --- |
| Unreached | 20 s after the first play command | The TV cannot reach your server |
| Reached | 60 s after the last play command, or at once when the TV gives up | Playback did not start: conversion or format |
| Unknown | 60 s after the last play command | Playback did not start: could not tell |

Decisions:

- **Casting stays direct.** Relaying the stream through the PC was considered
  and rejected: it hides a server problem that every other device still has,
  and adds a second path to maintain.
- **Evidence:** the receiver reports its capabilities once per app launch,
  after a bitrate test, and tries again on each command until that works. The
  report updates its `Chromecast` session on the server. Desktop compares that
  session with a copy taken before connecting. It does not compare clocks.
- **Only this TV counts:** the receiver's device id is `btoa()` of the
  `receiverName` Desktop sends, without special characters. When the name has
  none left (for example a Chinese name), any Chromecast session counts.
- **"Unreached" only if Desktop launched the app** (`launched` in
  `sessionState`). An app that was already running may have reported before, so
  its silence proves nothing; the result is then "unknown".
- **Pressing play again does not restart the 20 s**: the owner pressed it three
  times within 20 s.
- The dialog lists usual causes; it does not test DNS or the certificate.
- The log now also records when the TV starts and stops playback.

Checked with 9 checks in `tests/js/test_cast_player.js`, `launched` in
`test_cast`, and `desktopCastPlayer.js` run against Jellyfin 12.4.0 (non-admin
user) and the live stable receiver 1.3.2 in Chromium with a stubbed Cast
framework: server reachable but no playback (with the 60 s limit shortened),
server unreachable, and unreachable for a TV that had worked before. All three
gave the right dialog.

**First real TV (2026-12-26, Windows portable build of PR 3):** Den TV, away
from home, server at its public HTTPS address. The TV stayed on **Ready to
cast** and Desktop showed **The TV cannot reach your server**. So Den TV does not
complete its first requests to that address.

**Resolved (2026-12-27):** the server's name had only an IPv6 (AAAA) record. Its
certificate chain was complete. After the owner added IPv4 access (DNS and
router), Den TV played the same film from the same address, with no change to
the app. So the TV was not using IPv6, although a laptop on the same network
was. A server that TVs should reach needs an IPv4 address as well.

## Playback stops part-way through a film (open, 2026-12-10)

**Symptom.** Black Panther cast from Desktop to a real Chromecast (Loft TV)
stopped twice, at 6:19 and 5:50 into the film. The TV went back to "Ready to
Cast"; Desktop stayed connected. A third cast, started at 21:30, played for
more than 50 minutes.

**The stops follow the position in the film, not elapsed time** (from the
server log's start and stop times and ffmpeg command lines):

| Run | Server conversion starts at | Time playing | Stopped at |
|---|---|---|---|
| 1 | 0:00 | 6 min 46 s | 6:19 |
| 2 | 0:00, the TV resumed part-way in | 3 min 35 s | 5:50 |
| 3 | 21:30, a separate conversion | 50+ min | — |

Runs 1 and 2 played for very different times but stopped within 30 s of each
other in the film. The TV loads about 30 s ahead of what it shows, so a bad
piece at about 6:20–6:30 (pieces 63–65 at 6 s each) would fit both. Run 3
never passed through that part of the film, so it does not count against a
stream fault there.

**What the server log shows** (Jellyfin 12.4, read against the server source):

- In both failed runs ffmpeg had already converted the whole film, with exit
  code 0, about 90 seconds after starting. The 60-second HLS kill timer never
  fired, and the progress reports continued until the stop.
- The cleanup was started by the TV's own stop report:
  `PlaystateController.ReportPlaybackStopped` first kills the job ("Deleting
  partial stream file(s)", then a 1.5 s wait) and only then logs "User …
  stopped playback". The log has the lines in that order, 1.8 s apart.
- So the receiver ended playback itself. The server neither cut the stream
  off nor timed out.

**Why the receiver says nothing** (Jellyfin receiver v1.3.2, `maincontroller.ts`):

- It has no handler for player `ERROR` events, no retry, and no `playbackerror`
  message for errors that happen while playing.
- Its `MEDIA_FINISHED` handler reports any ending except `INTERRUPTED` to the
  server as an ordinary stop. A decode or network error, the end of the file,
  and a Stop command all look the same from Desktop and in the server log.
- Production receiver builds disable logging, so the real reason (the CAF
  `endedReason`) is not visible anywhere we can reach.

**What the sender does** (checked message by message against Jellyfin Web's
own Chromecast player, `plugins/chromecastPlayer/plugin.js`):

- `PlayNow`, `Seek`, track changes, `maxBitrate`, item stubs and start
  position are identical. The one difference is that Desktop does not send
  `subtitleAppearance`, which only styles subtitles.
- Desktop lists `EndSession` in its supported commands, so **Disconnect → Yes**
  also stops the TV, where the official sender leaves it playing. This is
  intentional and is not involved here.
- The native channel (`src/cast/CastSession.cpp`) sends a heartbeat every 5 s
  and answers the receiver's. It ends a session only on a `CLOSE`, a receiver
  status without the Jellyfin app, 30 s with no message, or a socket error,
  and each of those also returns Desktop to local playback. Desktop stayed
  connected, so none of them happened. The channel carries commands and
  status only; the TV fetches the video from the server itself.
- The Desktop sender never sends `Stop` on its own. Shared Jellyfin Web code
  can call `stop()` on whichever player is active, Cast included, and the
  official sender is exposed to the same calls:
  - theme music, when you browse away from an item that started a theme song
    (`components/themeMediaPlayer.js`, `stopIfPlaying`);
  - `playbackmanager.js`, when the play queue is emptied or a play request
    fails.

**Why the stream looks the way it does:**

- The receiver's device profile caps AAC at 2 channels and prefers fMP4 HLS
  segments (`deviceprofileBuilder.ts`). So the 5.1 AAC track is re-encoded to
  stereo, with `libfdk_aac` and the server's "Dave750" downmix, while video
  is copied into 6-second fMP4 pieces.
- `-copyts -avoid_negative_ts disabled` is hard-coded for HLS in
  `DynamicHlsController.cs`. `-start_at_zero` and `-fflags +genpts` are added
  because video is copied. None of these can be changed in the server's
  settings.
- The frequent ffmpeg warnings `Packet duration: -16 … out of range` / `pts
  has no value` come from the mp4 muxer. They fire when an audio packet at the
  start of a 6-second piece begins 16/48000 s before the previous piece ended.
  21.33 ms (one AAC frame) minus 16 ticks is exactly 21 ms, which suggests the
  source's audio timestamps are rounded to whole milliseconds. The muxer moves
  that packet by 17 ticks and drops nothing. The run that played for 50
  minutes had the same warnings throughout, so these warnings alone are
  probably not the cause. This explanation comes from FFmpeg's `movenc.c` as recalled; it has
  not been checked against that version's source.
- Reproduced with jellyfin-ffmpeg 8.1.3 and the server's exact command on
  synthetic files: clean audio gives no warnings. A backward audio step of
  more than one frame gives `Non-monotonic DTS` warnings. Neither stopped
  playback here, since there is no receiver to play the result.

**Still open:**

- Check 5:00–7:30 of the file on the server with
  [`dev/cast/check-stream.sh`](../../dev/cast/check-stream.sh)
  (`300 450`).
- Confirm on the TV: cast Black Panther and seek to 5:00. It should stop
  between 5:50 and 6:30 if the stream is at fault.
- Media segments (intro and outro skipping), which seek or skip tracks on any
  player by position, are ruled out: the item reports `HasSegments: false`.
- Theme music (`stopIfPlaying` above) depends on browsing, so it would not
  stop two runs at the same point in the film. It is unlikely.
- Does the same film stop at the same point when cast from the phone app?
- If the stream is at fault: try TS segments instead of fMP4. Changing
  `SegmentContainer=mp4` to `ts` in the receiver's profile or request would
  do it, but needs a receiver or server change. Or remux the file, which
  rewrites its audio timestamps.

**Desktop offers to resume (2026-12-12).** The owner chose an app-side
workaround while the server side is checked. When the TV ends a video by
itself, Desktop asks **Playback stopped: <title> stopped on <TV> at 6:19.
Start it again from 6:09?** with **Resume** and **Close**
(`_offerResume` in `native/desktopCastPlayer.js`). **Resume** sends `PlayNow`
for the same item from 10 s earlier, with the same media source, audio and
subtitle track. The server then starts a new conversion from there, which is
what made run 3 above play on. Decisions:

- **Only stops Desktop did not ask for.** The receiver reports every ending
  the same way, so the stop is told apart on the sender: Desktop's own `Stop`
  (stop button, theme music, switching player, Disconnect) clears
  `_playNextAfterEnded` first and is never offered back. A stop from the TV
  remote or another sender cannot be told apart from a fault, so it is asked,
  not resumed automatically.
- **Not in the first minute**: a conversion that fails at once (1917 below)
  would fail the same way again. **Not in the last 3 minutes**: the video
  finished.
- **Videos only**, not music.
- **Nothing is sent** if the session ended or something else started playing
  (for example the next episode) while the question was open.
- Uses Jellyfin Web's own `confirm()` dialog; without it (an older Web
  client) nothing is asked.
- Tests: 7 checks in `tests/js/test_cast_player.js` (offer and resume,
  declined, own Stop, near start and end, something else started, session
  ended, no `confirm`).

## Which files fail to cast, and why (2026-12-11)

How a file reaches the TV depends on what the TV's Jellyfin app says it can
play (`deviceprofileBuilder.ts`, from `canDisplayType` on the device). The
server picks one of three paths, shown in the log as `play_method`:

1. **Direct play.** The TV fetches the file as it is. Only when the
   container, video and audio all suit the TV, with audio of at most 2
   channels (AC3/E-AC3 excepted, if the TV says it supports them).
2. **Video copied, audio re-encoded** (`Transcode (v:direct a:aac)`). This is
   the path for most films, because 5.1 AAC, DTS or TrueHD audio must become
   stereo AAC. Video is copied into 6-second fMP4 pieces. The source's
   timestamps pass straight through (`-copyts`), so a fault in the file
   reaches the TV, which stops without an error message. Black Panther,
   Minions and the Avatar film took this path; Black Panther stopped at the
   same point in the film twice (above).
3. **Video re-encoded.** Needed when the TV cannot play the video: HEVC, AV1
   or VP9 it does not support, HDR on an SDR TV, a resolution, H.264 level or
   bit depth above its limits, anamorphic video, a bitrate above the cast
   limit, or picture-based subtitles (PGS, VobSub) that must be burned in.
   On this server that uses the NVIDIA encoder (`-hwaccel cuda`,
   `h264_nvenc`, `tonemap_cuda` for HDR).

**1917 took path 3 and failed at once.** It is a 4K HDR HEVC Matroska file,
so the server started a CUDA transcode with HDR tone mapping. ffmpeg exited
with code 187 29 ms after starting, before it produced anything. The TV then
waited about 35 s and reported a stop at 0 ms. ffmpeg failing that fast means
it could not set up the conversion (for example the GPU, its driver, or the
CUDA tone mapping filter), not that the file is bad. The reason is in that
job's log under `/var/log/jellyfin/` (`FFmpeg.Transcode-*.log` at 11:40:49).
If GPU transcoding is broken, every file that needs path 3 will fail to cast
this way, while playing fine in Desktop, which plays the file directly.

**Cause found (2026-12-12).** The newest `FFmpeg.Transcode-*.log` on the
server (an SDR 10-bit HEVC episode on Dec 11, a video conversion to
`h264_nvenc`) ends with:

```
[CUDA] cu->cuInit(0) failed -> CUDA_ERROR_NO_DEVICE: no CUDA-capable device is detected
Failed to set value 'cuda=cu:0' for option 'init_hw_device': Generic error in an external library
```

ffmpeg stops while opening the GPU, before reading the file. So **no video
conversion works on this server**, HDR or not; tone mapping is never reached.
The Jellyfin process cannot see an NVIDIA GPU. Usual causes on a Linux
package install: the NVIDIA kernel module is not loaded (often after a kernel
update without a rebuilt driver), the `/dev/nvidia*` device files are missing
or not readable by the `jellyfin` user, or the service is sandboxed from
devices. Next checks: `nvidia-smi`, `lsmod`, `ls -l /dev/nvidia*`, the
service's device settings. Workaround until fixed: set hardware acceleration
to **None** in the server's Playback → Transcoding settings (conversion on the
CPU; 4K HDR tone mapping may be too slow for real time).

**Hardware (2026-12-12).** The server (Ubuntu 24.04 packages) has an NVIDIA
GeForce GTX 1060 6GB (GP106, Pascal) and the CPU's Intel UHD Graphics 630.
`nvidia-smi` is not installed, `/proc/driver/nvidia/version` does not exist
and no `nvidia` module is loaded: **the NVIDIA driver is not installed at
all**, while Jellyfin is set to NVENC. Two ways to fix it:

- Install the NVIDIA driver, **series 580**: the last one that supports Pascal
  cards (per NVIDIA's announcement as remembered, not checked here). Ubuntu
  also offers 595, which would not drive this card. Needs a reboot, and key
  enrolment if Secure Boot is on.
- Or use the Intel UHD 630 (QSV/VAAPI in Jellyfin): no driver install, the
  `jellyfin` user needs access to `/dev/dri/renderD*` (the `render` group).

`dpkg -l` shows the 580 driver **was** installed and later removed:
`nvidia-dkms-580-server` 580.178.04 is in state `rc` (removed, configuration
kept), while `nvidia-kernel-common-580-server` is still installed at a newer
580.196.07. Kernel 6.8.0-155-generic. So the fix is to reinstall the
`580-server` driver packages; `/var/log/apt/history.log*` shows what removed
it, to stop it happening again.

**What removed it** (`/var/log/apt/history.log*`): on 2026-07-25
`unattended-upgrade` moved the driver from the 535-server series to
580-server and installed every 580 package as *automatic*, i.e. only
needed by something else. Once nothing installed by hand depended on them,
a manual `apt autoremove -y` on 2026-11-25 removed the whole driver,
`nvidia-driver-580-server`, `nvidia-dkms-580-server`,
`libnvidia-encode/decode-580-server` and `dkms` included. GPU conversion has
failed since then, before all the cast tests here. Secure Boot is off. Fix:
`apt install nvidia-driver-580-server linux-headers-$(uname -r)
linux-headers-generic`, which also marks the driver as installed by hand so a
later `autoremove` keeps it; then reboot and check with `nvidia-smi` and an
`h264_nvenc` test as the `jellyfin` user.

**Restored (2026-12-12).** After the reinstall and a reboot, `nvidia-smi`
shows the GTX 1060 on driver 580.196.07 (CUDA 13.0), and
`nvidia-driver-580-server` is marked as installed by hand. The card idled in
P0 at 28 W with persistence mode off; starting `nvidia-persistenced` (a static
unit on Ubuntu: `systemctl start`, not `enable`) let it drop to P8. Still to
check: the `h264_nvenc` test as `jellyfin`, then casting 1917.

**Checked (2026-12-12).** The `h264_nvenc` test as `jellyfin` encoded all 72
frames at 4.9× with no CUDA error. Casting 1917 again started a conversion
that ran to the end of the film (1:58:57, 171,176 frames at 274 fps, 11.4×
real time, fMP4 pieces); before the fix the same conversion stopped after
29 ms. The owner confirmed 1917 played fine on Loft TV. **The 4K/HDR
problem is solved on the server; Desktop needed no change.**

**Loft TV is a Chromecast Ultra** (model NC2-6A5-D, per the model table in
Wikipedia's Chromecast article). Google lists it as playing H.264 up to level
4.2 at 1080p/60, HEVC Main and Main10 up to level 5.1 at 4K/60, VP9 profiles
0 and 2 up to 4K, and HDR10 and Dolby Vision; no AV1
([Supported Media](https://developers.google.com/cast/docs/media)). The
receiver asks the device about each resolution and about HDR
(`getMaxResolutionSupported`, `hasHdrSupport` in `codecSupportHelper.ts`). The
device answers for itself **and the screen it is plugged into**. The Loft TV
is 4K but not HDR, so (`deviceprofileBuilder.ts`, per codec):

- HEVC is allowed up to 4K, SDR only. H.264 is allowed only up to level 4.2,
  which is 1080p. HDR10, HLG and Dolby Vision are not allowed at all.
- 1917 is HDR, so its video had to be converted. The server converts to H.264
  (`h264_nvenc`), and H.264 is capped at 1080p on this device, so it scaled
  to 1920×800 and tone-mapped to SDR. Downscaling there is expected, not a
  fault.

On this setup, video conversion, which currently fails on the server, is
needed for: every HDR or Dolby Vision file, 4K H.264, H.264 above level 4.2,
AV1, and files with picture-based subtitles turned on. 4K HEVC in SDR should
play without conversion. This last point comes from the device's published
limits; it has not been tried.

## Protocol compliance review (2026-12-11)

The Desktop sender was checked against these sources:

- Open Screen's `cast_channel.proto` and `message_framer.cc` (Google's open
  source Cast code);
- the community protocol description in node-castv2's README (there is no
  public Cast V2 specification);
- RFC 6762, Multicast DNS;
- Google's sender design checklist;
- for the Jellyfin messages, the official Jellyfin Web sender and the
  receiver source.

| Requirement | Source | Desktop |
|---|---|---|
| CastMessage fields 1–7: version `CASTV2_1_0` (0), source, destination, namespace, payload type `STRING` (0), `payload_utf8` | cast_channel.proto | Meets (`CastMessage.cpp`); unknown fields such as 8–9 are skipped |
| 4-byte big-endian length before each body; body at most 65 536 bytes | message_framer.cc | Meets; incoming bodies over 64 KiB are refused, outgoing frames are capped at 64 KiB including the header (4 bytes stricter) |
| TLS to port 8009 (port taken from the SRV record) | node-castv2 | Meets |
| `CONNECT` to `receiver-0` and to the app's `transportId` before sending; `CLOSE` on leaving | node-castv2 | Meets (`CastSession.cpp`) |
| Heartbeat `PING`/`PONG` about every 5 s | node-castv2 | Meets: pings every 5 s, answers PINGs, gives up after 30 s of silence |
| `requestId` on receiver-namespace requests | node-castv2 | Meets, counting up from 1 |
| `LAUNCH`, `STOP`, `GET_STATUS`, `SET_VOLUME` (level or muted) payloads | node-castv2 | Meets |
| Jellyfin `urn:x-cast:com.connectsdk` messages | Jellyfin Web sender | Meets; only `subtitleAppearance` is not sent |
| Volume control, kept in step with other senders | sender checklist | Meets: the receiver's volume comes from `RECEIVER_STATUS` |
| Disconnect without stopping the TV; stop casting | sender checklist | Meets: **Disconnect** asks whether to stop the TV |
| Reconnect to a still-running session when the sender restarts or the network returns | sender checklist | Meets since 2026-12-11: rejoins after a lost connection, and after a restart |
| Continuous queries from port 5353: first two at least 1 s apart, then intervals at least doubling, capped at 60 min | RFC 6762 §5.2 (MUST) | Meets since 2026-12-11 |
| Known-Answer Suppression, listing only records with more than half their TTL left | RFC 6762 §5.2, §7.1 | Meets since 2026-12-11; a `PTR` is also left out while its receiver's `SRV`, `TXT` or `A` record needs refreshing |
| Known answers that do not fit: TC bit, then packets without the question, sent straight after | RFC 6762 §7.2 | Meets since 2026-12-11 (packets up to 1472 bytes) |
| Refresh records of interest at 80, 85, 90, 95 % of TTL plus up to 2 % | RFC 6762 §5.2 | Meets since 2026-12-11; one random offset per received packet, so a receiver's records refresh together. Records of other services are not cached. A record due for refresh is also asked for directly |
| Queries from another port are one-shot queries | RFC 6762 §5.1 | Meets: sent once per round, or as every query when port 5353 is unavailable |
| First query delayed 20–120 ms; QU bit on the first query of a round only | RFC 6762 §5.2, §5.4 (SHOULD) | Meets since 2026-12-11 |
| Answers to one-shot queries have TTLs of at most 10 s | RFC 6762 §6.7 | Handled: kept for at least 120 s and refreshed |
| Goodbye (TTL 0): keep the record with TTL 1, delete a second later | RFC 6762 §10.1 | Meets since 2026-12-11; the receiver is hidden at once |
| Cache-flush bit; records in other hosts' queries not cached | RFC 6762 §10.2, §7.1 | Meets: one record per name and type, replaced by each answer; queries are never cached |
| Another host's identical QM query, with no known answers we lack, counts as ours | RFC 6762 §7.3 (SHOULD) | Meets since 2026-12-11; our own looped-back queries are ignored |
| Packets within the interface MTU | RFC 6762 §17 | Meets: queries up to 1472 bytes |

The gaps found in the first review were not on the playback path, so they do
not explain the stream failures above, which happen between the TV and the
server.

Chromium's keep-alive constants could not be fetched (the source paths have
moved), so the 30 s silence limit is checked only against the
5-second heartbeat in node-castv2.
