# Publishing a Windows release

Releases of this fork are built and published by the **Release Windows build** workflow ([release-windows.yml](../../.github/workflows/release-windows.yml)). It runs only when someone starts it.

1. Add the release notes as `docs/releases/<tag>.md` on the branch to release, for example `docs/releases/v2.1.0-pre2-fork.1.md`. Write the body only. The workflow appends a **Build** section with the exact commit and run link.
2. On GitHub, open **Actions → Release Windows build → Run workflow**. Choose the branch to release (`master`, or the development branch it was prepared on), enter the tag, and leave **Mark as a pre-release** ticked for test builds.
3. The workflow then:
   - checks that the tag is new and its notes file exists;
   - builds the Windows app with [build-windows.yml](../../.github/workflows/build-windows.yml), which runs the Windows unit tests and the portable package check;
   - builds the Cast probe with [build-cast-probe.yml](../../.github/workflows/build-cast-probe.yml), which runs the probe tests;
   - publishes the release with the installer `.exe`, the portable ZIP, `Jellyfin-Cast-Probe.exe`, and `SHA256SUMS.txt`, tagging the commit that was built.

If any build, test, or file check fails, nothing is published. The run takes about 25 minutes, mostly the Windows build.

The files are not code-signed, so Windows SmartScreen warns on first launch.

Cloud Claude sessions cannot create releases directly. The repository owner starts this workflow.
