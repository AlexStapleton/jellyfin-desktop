# Chromecast integration options

**Status:** CAST-2 research. No receiver is reachable from this lab. CAST-1 and the hardware proof are still pending.

Jellyfin Web loads Google's sender SDK and waits for the host's Cast capability. Current Desktop embeds Qt WebEngine and has no native sender. Advertising the Chromecast feature in the native shell would change feature detection without implementing discovery, a session, or playback. [Jellyfin Web Cast plugin](https://github.com/jellyfin/jellyfin-web/tree/release-10.11.z/src/plugins/chromecastPlayer)

| Option | Role | First evidence needed |
| --- | --- | --- |
| Chrome and Jellyfin Web | User can start casting from the same server in a supported sender while the fork develops native support. Useful as a baseline and potential handoff. | Confirm Chrome discovers the receiver, then confirm Jellyfin Web lists it and can play the fixture. These are distinct observations. |
| A Google-supported sender embedded in Desktop | Best fit for reusing Jellyfin Web's sender behavior if a supported Windows embedding exists. | Confirm official support, distribution terms, and the actual browser capability in the chosen runtime. The Chrome reference app demonstrates a browser sender. It does not demonstrate that Qt WebEngine supplies the required host features. |
| A Windows-native Cast adapter | Can provide a sender independent of Qt WebEngine. Public implementations can help evaluate protocol and deployment requirements. | Verify discovery and session lifecycle against the Jellyfin receiver, support for the existing application identity and messages, dependencies and redistribution, and compatibility with the native bridge policy. |

[Google Chrome sender reference](https://github.com/googlecast/CastVideos-chrome) · [Jellyfin receiver](https://github.com/jellyfin/jellyfin-chromecast) · [PyChromecast, MIT](https://github.com/home-assistant-libs/pychromecast) · [go-chromecast, Apache-2.0](https://github.com/vishen/go-chromecast)

## Proof to run before choosing an implementation

1. On the same Windows PC and receiver network, record the Desktop target list and use the standalone probe to test discovery. Record the Chrome browser and Jellyfin Web target lists when Chrome is available. [Probe instructions](https://github.com/AlexStapleton/jellyfin-desktop/tree/codex/cast-probe/dev/cast)
2. Use the probe with a disposable account and one authorized receiver. Verify discovery, start the Jellyfin receiver session, play a known-good H.264/AAC title, and stop. Record receiver reachability of the server address. A generic video cast does not establish that Jellyfin auth, playback reporting, or its receiver work.
3. Verify that ending the Cast session restores local playback. Check failures for receiver loss, unreachable server, and logout or server switch. Keep Cast control messages, test credentials, and tokens out of diagnostic output.
4. Record the Windows dependency footprint, licensing review, and user flow. Use the results to decide whether to implement a native adapter or keep a browser handoff.

Jellyfin Web's Cast message includes session and server details so the receiver can stream from the server. The fixture's loopback URL works for a client on that machine. Use a separate receiver-reachable fixture for CAST-1 and CAST-2. Full native integration needs the reviewed [bridge contract](bridge-inventory.md).
