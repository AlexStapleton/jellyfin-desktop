<!-- Draft notes for the next release. At release time, rename this file to
docs/releases/<tag>.md (the release workflow reads that file), set the
version in the first line, and fill in "What was tested". -->

Jellyfin Desktop NEXT from the [AlexStapleton/jellyfin-desktop](https://github.com/AlexStapleton/jellyfin-desktop) fork. This is the fork's own build, not an official release of the Jellyfin project. It is [v2.4.1](https://github.com/AlexStapleton/jellyfin-desktop/releases/tag/v2.4.1) plus the changes below.

## Changes

Six changes from the original Jellyfin Desktop (upstream), with their authors' commits:

- **Window size is remembered.** Opening and closing the app without resizing the window no longer deletes the saved size. (upstream #1323)
- **Fullscreen stays on when the app is opened again.** On desktop Linux, starting the app while it was already running fullscreen put it back in a window. (upstream #1329)
- **Windows 11 with HDR: screen flashing in fullscreen.** The fullscreen window now keeps a 1-pixel border, Qt's documented workaround for the screen flashing every 1–2 seconds, mostly seen with Intel graphics. (upstream #1375)
- **Force transcoding of HDR** now works when the Dolby Vision option is on too. Before, the Dolby Vision option overrode it and HDR could still be sent. (upstream #1388)
- **New GPU settings for the web interface** in Client Settings: GPU Acceleration, GPU Compositing and GPU Rasterization, for graphics glitches or high memory use. The defaults change nothing; a change needs a restart. The `--disable-gpu` command line option, which did nothing before, now works. (upstream #1362)
- **macOS: window tiling** shortcuts and the Move & Resize menu work on macOS 15 and later. (upstream #1244)

Fixes of this fork:

- **A maximized or fullscreen window stays that way** when it comes back from the Windows tray, or when it was minimized and the app is opened again. Before, it came back at its normal size.
- **Pinch-to-zoom works on the very first launch.** It was off until the app was started a second time.
- **Casting says why it did not start.** When the TV shows nothing after you press play, the app asks the server whether the TV contacted it, and says whether the TV cannot reach the server or reached it but did not play. Before, the TV stayed on **Ready to cast** and the app said nothing.
- **Copy Stream URL works** when connected over HTTPS. Before, it did nothing.
- The README's download links lead to this fork's builds. They led to upstream's, and some no longer worked.

## Known issues

## What was tested

To be filled in at release time.
