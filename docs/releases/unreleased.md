<!-- Draft notes for the next release. At release time, rename this file to
docs/releases/<tag>.md (the release workflow reads that file), set the
version in the first line, and fill in "What was tested". -->

Jellyfin Desktop NEXT from the [AlexStapleton/jellyfin-desktop](https://github.com/AlexStapleton/jellyfin-desktop) fork. This is the fork's own build, not an official release of the Jellyfin project. It is [v2.5.0](https://github.com/AlexStapleton/jellyfin-desktop/releases/tag/v2.5.0) plus the changes below.

## Changes

Four fixes from the original Jellyfin Desktop (upstream), with their authors' commits. Upstream had not merged them yet:

- **The app is usable again after an episode ends with autoplay off.** When another episode was queued, the screen stayed black and no page could be scrolled until the app was restarted. Now the episode's artwork shows, and pages scroll. (upstream #1395 and #1405) This fork also removes the artwork when you leave the player; with the upstream fix alone it stayed behind every page.
- **4K is scaled down again when HEVC is forced to be converted.** With **force transcoding of HEVC**, **allow transcoding to HEVC** and **force transcoding of 4K** all on, the server kept the 4K size. (upstream #1360) **This changes something:** while HEVC is forced to be converted, the server now always converts to H.264, even if converting to HEVC is allowed.
- **Music no longer keeps the screen awake.** Video still does, until it is paused or stopped. (upstream #1386)
- **Ready for Jellyfin 13:** its web interface shows a loading spinner while a video buffers, which would have stayed on the screen. Jellyfin 12.4 does not show it. (upstream #1358)

## Known issues

## What was tested

To be filled in at release time.
