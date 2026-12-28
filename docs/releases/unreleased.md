<!-- Draft notes for the next release. At release time, rename this file to
docs/releases/<tag>.md (the release workflow reads that file), set the
version in the first line, and fill in "What was tested". -->

Jellyfin Desktop NEXT from the [AlexStapleton/jellyfin-desktop](https://github.com/AlexStapleton/jellyfin-desktop) fork. This is the fork's own build, not an official release of the Jellyfin project. It is [v2.5.1](https://github.com/AlexStapleton/jellyfin-desktop/releases/tag/v2.5.1) plus the changes below.

## Changes

Security, done by this fork:

- **Only your server can use the app's controls.** Every page in the window could control playback, change settings and use the other functions the app gives to Jellyfin. If your server sent the window to another site, for example to sign in, that site could too. Now only your server and the pages that come with the app can. Signing in through another site still works.
- **A server used over HTTPS cannot load scripts or data over unencrypted HTTP any more**, as in a browser. Servers used over plain HTTP work as before.

Fixes, done by this fork:

- **Linux: the app no longer freezes at start-up** when the PipeWire audio system is installed but not running. It happened now and then with PipeWire 1.6.0 to 1.6.11, because of a bug in PipeWire.

## Known issues

## What was tested

To be filled in at release time.
