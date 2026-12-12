# Publishing a Windows release

Releases of this fork are built and published by the **Release Windows build** workflow ([release-windows.yml](../../.github/workflows/release-windows.yml)). It runs only when someone starts it.

1. Add the release notes as `docs/releases/<tag>.md` on the branch to release (changes since the last release are drafted in [`unreleased.md`](unreleased.md): rename it and fill in the version), for example `docs/releases/v2.1.0-pre2-fork.1.md`. Write the body only. The workflow appends a **Build** section with the exact commit and run link.
   Pick the tag one above the newest on the [Releases page](https://github.com/AlexStapleton/jellyfin-desktop/releases). A tag that already exists stops the workflow before it builds anything; the notes file must use the same tag in its name.
2. On GitHub, open **Actions → Release Windows build → Run workflow**. Choose `master` as the branch to release (it holds all fork work), type the tag (the field has no default, so a previous release's tag can't be submitted by accident), and leave **Mark as a pre-release** ticked for test builds.
3. The workflow then:
   - checks that neither the release nor the tag exists yet, that the notes file exists, and that the tag is `v` + the contents of [`VERSION`](../../VERSION), optionally followed by a suffix (for example `v2.2.0`, or `v2.2.0-fork.1`, while `VERSION` is `2.2.0`);
   - builds the Windows app with [build-windows.yml](../../.github/workflows/build-windows.yml), passing the tag's suffix, if any (`-fork.1`), to CMake as `VERSION_SUFFIX`, and runs the Windows unit tests and the portable package check;
   - builds the Cast probe with [build-cast-probe.yml](../../.github/workflows/build-cast-probe.yml), which runs the probe tests;
   - publishes the release with the installer `.exe`, the portable ZIP, `Jellyfin-Cast-Probe.exe`, and `SHA256SUMS.txt`, tagging the commit that was built.

If any build, test, or file check fails, nothing is published. The run takes about 10 minutes (8 to 12 for the releases so far), mostly the Windows build.

The files are not code-signed, so Windows SmartScreen warns on first launch.

Cloud Claude sessions cannot create releases directly. The repository owner starts this workflow.

## Version numbers

The app, the installer's version and the file names use `VERSION` plus the tag's suffix, if any: `v2.2.0` produces `JellyfinDesktop-2.2.0-x64.exe` and the app reports `2.2.0`; `v2.2.0-fork.1` produces `JellyfinDesktop-2.2.0-fork.1-x64.exe`. Builds outside the release workflow have no suffix. Locally, pass `-DVERSION_SUFFIX=-fork.1` to CMake to get the same.

The fork's releases up to `v2.1.0-pre2-fork.5` used upstream's `VERSION` (`2.1.0-pre2`) with a `-fork.N` suffix. From 2.2.0 the owner chose to give the fork its own version: `VERSION` is `2.2.0`, ahead of upstream, and the release is tagged `v2.2.0` without a suffix. A future official upstream 2.2.0 would have the same version number, so the in-app update check would not offer it over this build, and its installer would replace this one (same `AppId`). For a test build of the next version, bump `VERSION` and use a suffix such as `-rc.1`.

The installer keeps upstream's Inno Setup `AppId`, so a fork installer upgrades an existing install, including an upstream one, and upstream installers replace the fork. A separate `AppId` would stop upgrades of existing installs.

### Update check and self-update

Builds made with `-DCHECK_FOR_UPDATES=ON` (the Windows and macOS workflows) check this fork's releases, not upstream's. The app asks the GitHub API for the newest releases of `UPDATE_REPOSITORY` (a CMake cache variable, default `AlexStapleton/jellyfin-desktop`), pre-releases included, and takes the newest one that is not a draft. A release is offered only when it is newer than the app. Versions compare as in `native/updatePlugin.js` and `Updater::compareVersions`: numbers numerically, a suffix such as `-rc.1` or `-pre2-fork.3` below the plain version, and numbers inside a suffix numerically (`-fork.10` is newer than `-fork.9`).

Where the user sees it:

- **At startup**, if a newer release exists, a pop-up offers it. The **Check For Updates** setting (`checkForUpdates`) turns this off. The app asks GitHub once per run.
- **Client Settings → Updates** (at the bottom) shows the version, **Check for updates** (always available in these builds, also with the setting off), and the newest release's state.

What **Update now** / **Download and install** does (`src/system/Updater.cpp`, `SystemComponent::installUpdate`):

1. Only an installed Windows copy updates itself: not portable, with `unins000.exe` next to the app, and with an Inno uninstall entry (`HKCU` for a per-user install, `HKLM` for all users) whose `InstallLocation` is the app's folder. Everywhere else (portable ZIP, macOS, Linux) the button opens the release page.
2. The app downloads the release's `SHA256SUMS.txt` and `JellyfinDesktop-<version>-x64.exe`, both from the release's own download folder on GitHub (asset URLs anywhere else are ignored), into the cache folder's `updates/`. The installer must match the hash listed for it, or it is deleted. A download that receives nothing for 60 s fails.
3. A native dialog (not the web page) asks **Install and restart** or **Later**. The page can start a check or a download of the newest release, but cannot install anything or name a URL.
4. The file is hashed again, the installer starts with `/SILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS`, `/CURRENTUSER` or `/ALLUSERS` (the mode of the existing install), `/DIR="<app folder>"`, `/RELAUNCH=1` and `/LOG="<cache>\updates\install.log"`, and the app quits. An all-users install asks for administrator rights (UAC). The installer's `[Run]` entry for `/RELAUNCH=1` starts the app again, as the original user.

The checksum guards against a broken or swapped download, not against a compromised GitHub account or release: the files are not code-signed. The installer asks nothing about the Visual C++ runtime: it copies the bundled DLLs into the app folder when Windows has no runtime at least as new, and otherwise uses the system's. A silent uninstall keeps user data.

Only builds that contain the updater (after 2.2.1) can update themselves; 2.2.1 and older show the pop-up and open the release page. The Windows CI build checks the silent upgrade: it installs the installer per user, runs it again with the updater's arguments, and checks that it upgrades in place and starts the app again. The check waits for the installer process alone: `Start-Process -Wait` would also wait for the relaunched app and never return.

## Updating libmpv

The Windows build downloads two libmpv archives from SourceForge and refuses them unless their SHA-256 matches a pinned value. To move to a new mpv build:

1. Set the new `MPV_VERSION` in [build-windows.yml](../../.github/workflows/build-windows.yml) and [dev/windows/common.bat](../../dev/windows/common.bat).
2. Download `mpv-dev-x86_64-v3-<MPV_VERSION>.7z` and `mpv-dev-x86_64-<MPV_VERSION>.7z` from `https://sourceforge.net/projects/mpv-player-windows/files/libmpv/` and run `sha256sum` on them (PowerShell: `Get-FileHash`).
3. Put the hashes in `MPV_SHA256_X86_64_V3` and `MPV_SHA256_X86_64` in both files, and update the "Recorded" note in build-windows.yml.

A checksum failure in CI on an unchanged `MPV_VERSION` means the download changed; do not update the hash without finding out why.

To compare the two builds of a new version, run the `bench-libmpv` workflow ([dev/bench](../../dev/bench/README.md)); it reads the version and hashes from `dev/windows/common.bat`.

## Updating Inno Setup

The Windows build installs a pinned Inno Setup instead of the runner's copy. To move to a new version:

1. Find the release on [Inno Setup's GitHub releases](https://github.com/jrsoftware/issrc/releases). The tag looks like `is-6_7_1`, and the installer is `innosetup-6.7.1.exe`.
2. Download the installer and run `sha256sum` on it (PowerShell: `Get-FileHash`).
3. Set `INNO_VERSION`, `INNO_TAG` and `INNO_SHA256` in the **Install Inno Setup** step of [build-windows.yml](../../.github/workflows/build-windows.yml).

## Debian and Ubuntu packages

The bundled MpvQt needs Qt 6.7 or newer, so the `.deb` builds only on Ubuntu 26.04 (resolute) and Debian 13 (trixie) and later. Older releases stop at `dpkg-checkbuilddeps` with `qt6-base-dev (>= 6.7)` unmet. For a new release, add an entry at the top of [debian/changelog](../../debian/changelog), for example `2.2.0-1`. For a pre-release use `~`, for example `2.3.0~rc1-1`: the `~` keeps it below the final `2.3.0`.
