# Radeon 780M playback

## GPU-1 — Determine whether the fork still crashes

**Needs:** WIN-1, a Windows 11 Radeon 780M test machine, Server 12.4, and the title that crashed in 1.12.0. The old client played the title with hardware decoding disabled after crashing with `auto-copy`.

- Compare **Copy** and **Disabled** in separate runs of the same fork build. Keep title, selected tracks, server, and driver fixed. Record mpv version, GPU driver, codec and profile, subtitle type, server playback method, and result. Verify the effective `hwdec` value in the client log.
- If one mode crashes, retain a redacted startup and playback log plus the Event Viewer module and timestamp. Record whether playback reached the first frame. If both modes pass, retain this case in SRV-2 and close GPU-2 as unnecessary for this case.
- **Done:** Two comparable Windows results are recorded. Keep the status pending if the same machine or media is unavailable.

## GPU-2 — Fix a confirmed fork regression

**Needs:** A reproducible failure from GPU-1. Trace [settings](../../resources/settings/settings_description.json) through [PlayerComponent.cpp](../../src/player/PlayerComponent.cpp) to [MpvVideoItem.cpp](../../src/player/MpvVideoItem.cpp) and [OpenGLDetect.cpp](../../src/player/OpenGLDetect.cpp).

- Separate decode, renderer, and stream negotiation hypotheses by varying one input at a time. Review applicable mpv or upstream Windows changes. Choose a narrowly scoped dependency or code fix based on the evidence.
- Preserve the user's decoding preference and the **Disabled** fallback. Keep global defaults unless broader evidence supports changing them.
- **Done:** The original failure passes with the fix on the original hardware. Re-run SRV-2 playback checks affected by the change and confirm a second known-good title still plays.
