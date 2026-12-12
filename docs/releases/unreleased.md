<!-- Draft notes for the next release. At release time, rename this file to
docs/releases/<tag>.md (the release workflow reads that file), set the
version in the first line, and fill in "What was tested". -->

Jellyfin Desktop NEXT from the [AlexStapleton/jellyfin-desktop](https://github.com/AlexStapleton/jellyfin-desktop) fork. This is the fork's own build, not an official release of the Jellyfin project. It is [v2.3.0](https://github.com/AlexStapleton/jellyfin-desktop/releases/tag/v2.3.0) plus the changes below.

## Downloads

| File | What it is |
| --- | --- |
| `JellyfinDesktop-NEXT-x64.exe` | Windows x64 installer. It upgrades an existing install, fork or upstream. |
| `JellyfinDesktop-NEXT-x64.zip` | Portable build. Extract it and run `Jellyfin Desktop.exe`. Settings stay in the extracted folder, separate from an installed copy. |
| `Jellyfin-Cast-Probe.exe` | Standalone Chromecast diagnostic tool. It is not part of the app. |
| `SHA256SUMS.txt` | Checksums for the three files. |

The files are not code-signed. Windows SmartScreen may show **Windows protected your PC**. Choose **More info** → **Run anyway** if the checksum matches.

2.3.0 can install this release itself: **Client Settings → Updates → Download and install**, or **Update now** in the startup pop-up. This is the first release that an earlier version can install by itself.

## Changes

- **Resume after the TV stops a video by itself.** When the TV stops a video part-way through without being asked, Desktop asks: "*Title* stopped on *TV* at 6:19. Start it again from 6:09?" **Resume** starts it again 10 seconds earlier, with the same audio and subtitle tracks; the server converts it again from there. Not offered when you stopped it from Desktop, in the first minute, in the last 3 minutes, or for music. A stop from the TV remote or a phone also gets the question, because the TV does not say why it stopped.
- **Windows: old files are removed when upgrading.** Files that earlier versions installed and nothing uses any more (about 31 MB: the DirectX shader compiler, Qt's own translations, unused Quick Controls styles and plugins) are deleted by the installer.
- **Linux: media-control artwork** is given to the desktop as a small image file instead of inside every metadata update, so more desktops show it.
- **Client Settings works with a keyboard or remote.** Changing a setting keeps your place instead of jumping back to the top. Escape or Back closes it. Each setting's help is shown under it instead of in a mouse-only tooltip. The Updates section shows only the buttons that apply.
- **Connection screen.** Buttons show where the keyboard focus is, error text is easier to read, the error message is translated, small windows scroll instead of cutting off, and after 10 seconds a slow connection says it is still trying.
- **When a page cannot load**, a panel now says so, with **Reload** and **Change server**. Before, the message was hidden behind the page.
- **Smaller downloads.** The Windows installer is about 160 MB (was 188 MB) and no longer asks to install the Visual C++ Redistributable: when Windows does not have a new enough one, the app uses its own copy, as it already did for per-user installs. The Linux AppImage is about 280 MB (was 408 MB). Both no longer include the developer tools' built-in page; remote debugging with `chrome://inspect` still works.
- **Faster and lighter.** Opening the app while it is already running hands over to the running copy about a third faster. During playback, Windows sends far fewer messages between the page and the app. Unused code and files were removed.

## Known issues

- **A few films stop part-way through when cast** and the TV returns to **Ready to Cast**; Black Panther stopped at about 6:20 twice. The cause is still being checked on the server. Use **Resume** (above) to carry on.
- **4K, HDR and Dolby Vision films on a TV without HDR** need the server to convert the video. They fail to start if the server's video conversion is broken; on the tested server that was a removed GPU driver, now fixed. If they don't start, check the server's `FFmpeg.Transcode-*.log`.
- Subtitle styling on the TV uses the TV's defaults, and only one TV can be cast to at a time.
- `*.qmltypes` files from older versions stay in the app folder after an upgrade. They are small and harmless.
- What is still open overall is listed in the [roadmap](https://github.com/AlexStapleton/jellyfin-desktop/blob/master/ROADMAP.md#current-state-2026-12-12).

## What was tested

To be filled in at release time.
