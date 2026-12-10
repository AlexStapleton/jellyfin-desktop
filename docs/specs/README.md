# Fork implementation specs

Start with the [roadmap](../../ROADMAP.md) for status. These specs define the work and handoffs. A task ID stays stable when work moves to a PR or issue. Pick one task with satisfied prerequisites, read the referenced code on the working revision, and record the task ID, revision, checks, and remaining blockers in the roadmap. A source change or successful build alone does not satisfy a Windows or receiver acceptance check.

| Spec | Tasks | Handoff |
| --- | --- | --- |
| [Windows build](01-windows.md) | WIN-1 to WIN-3 | A labeled Windows x64 artifact and package smoke results |
| [Radeon playback](02-radeon.md) | GPU-1 to GPU-2 | A playback comparison and a targeted fix if warranted |
| [Server compatibility](03-server.md) | SRV-1 to SRV-3 | A versioned compatibility matrix and reproducible failures |
| [Native bridge](04-security.md) | SEC-1 to SEC-3 | A documented bridge contract and origin policy |
| [Chromecast](05-cast.md) | CAST-1 to CAST-3 | A receiver test and an integration decision |
| [Release and maintenance](06-release.md) | REL-1 to REL-3 | A release candidate with evidence tied to its revision |

WIN-1 supplies the first artifact for GPU-1, SRV-2, and CAST-1. SRV-1 and SEC-1 can start in parallel with packaging. SRV-2 establishes the login and server-switch baseline before SEC-2 or SEC-3 changes those flows. CAST-2 can evaluate options independently. CAST-3 uses the bridge contract from SEC-2 if it needs native APIs. Re-run the affected compatibility rows after each change that touches the player, bridge, or connection flow.

The cloud Linux build validates CTest and the connection screen. On Ubuntu 24.04 it uses Qt 6.9.3 from aqtinstall, because the packaged Qt 6.4 cannot build the pinned mpvqt 1.2.1. It configures with `-DUSE_STATIC_MPVQT=ON -DQTROOT=<qt>/6.9.3/gcc_64` and runs the app under Xvfb with `QT_QPA_PLATFORM=xcb`. Install `libxcb-cursor0` for the xcb platform plugin. Windows uses the pinned submodule and a different Qt and mpv build. Use the Windows artifact for Windows acceptance and a reachable test receiver for Cast acceptance. Mark checks that require these environments as blocked until evidence is available.

Test with disposable accounts and media. Store build IDs, test outcomes, and redacted logs in the tracker or linked issues. Leave credentials and private media on the test machines. Use plain capability tests for security acceptance. Keep release and scope decisions in the roadmap.
