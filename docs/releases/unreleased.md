<!-- Draft notes for the next release. At release time, rename this file to
docs/releases/<tag>.md (the release workflow reads that file), set the
version in the first line, and fill in "What was tested". -->

Jellyfin Desktop NEXT from the [AlexStapleton/jellyfin-desktop](https://github.com/AlexStapleton/jellyfin-desktop) fork. This is the fork's own build, not an official release of the Jellyfin project. It is [v2.4.0](https://github.com/AlexStapleton/jellyfin-desktop/releases/tag/v2.4.0) plus the changes below.

## Changes

- Casting: when playback is moved from Desktop to a TV with the cast button in the player, the player's timeline now follows the TV and "Ends at" shows a time. Before, the timeline stayed at 0 and "Ends at" read "Invalid Date", although the TV played and the controls worked. The Cast player was missing a function Jellyfin Web calls on every time update for a remote player (`playbackStartTime`), so each update failed, and the TV's state had no playback rate.

## Known issues

## What was tested

To be filled in at release time.
