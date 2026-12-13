<!-- Draft notes for the next release. At release time, rename this file to
docs/releases/<tag>.md (the release workflow reads that file), set the
version in the first line, and fill in "What was tested". -->

Jellyfin Desktop NEXT from the [AlexStapleton/jellyfin-desktop](https://github.com/AlexStapleton/jellyfin-desktop) fork. This is the fork's own build, not an official release of the Jellyfin project. It is [v2.4.0](https://github.com/AlexStapleton/jellyfin-desktop/releases/tag/v2.4.0) plus the changes below.

## Changes

- Casting: the video player screen now works after you move playback from Desktop to a TV with the cast button in the player. Before, the TV played and the basic controls worked, but on the PC:
  - the timeline stayed at 0 and "Ends at" read "Invalid Date";
  - the subtitle menu and the settings menu did not open;
  - the chapter buttons were missing and the chapter keys (Page Up, Page Down) did nothing;
  - these and the speed keys (`<`, `>`) caused script errors.

  Now the timeline and "Ends at" follow the TV, the subtitle menu (including **Off**) and the settings menu's repeat mode reach the TV, and the chapter buttons and keys seek on the TV. The speed keys still have no effect, because the TV plays at normal speed only. The cause was functions Jellyfin Web calls on a remote player that Desktop's cast player did not have (`playbackStartTime`, `supports`, `currentItem`, `currentMediaSource` and a few more).

## Known issues

## What was tested

To be filled in at release time.
