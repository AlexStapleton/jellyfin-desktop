# Jellyfin Server compatibility fixtures

This lab starts the official Jellyfin 10.11.11 and 12.4 images with separate configuration, a shared read-only media library, and an HTTPS reverse proxy. It publishes one loopback port. Run it on the same machine as the client under test. For Windows, the shell commands can run in WSL with Docker Desktop integration. Verify that Windows can reach the WSL-hosted port before recording results.

## Start the lab

Requires Bash, Docker Compose, FFmpeg with libx264 and AAC, OpenSSL, curl, and Python 3. Run from the repository root. Choose a dedicated fixture directory outside the repository and leave it out of commits. It holds the test CA private key, server data, and media.

```bash
export COMPAT_DIR="$(mktemp -d)"
bash dev/compat/prepare.sh
docker compose -p jellyfin-compat -f dev/compat/compose.yml up -d --wait --wait-timeout 120
bash dev/compat/check.sh
```

Reuse the saved directory path in later shells. Set `COMPAT_PORT` consistently if 18443 is already in use. The readiness check waits for a successful API response because the container may report healthy while the initial database migration is running. It confirms the API versions and the bundled Web entry points through HTTPS with certificate verification enabled.

| Server | Connection URL |
| --- | --- |
| 10.11.11 | `https://localhost:18443/jf10/` |
| 12.4 | `https://localhost:18443/jf12/` |

Trust only the generated public CA certificate, `$COMPAT_DIR/tls/ca.pem`, in the test user's certificate store. On Windows use the current-user **Trusted Root Certification Authorities** store while testing, then remove that CA by its matching thumbprint after the lab. Keep the private key local. Leave application certificate verification enabled.

## Set up the library and test account

1. Open each URL in a trusted browser and complete its setup wizard with a disposable account. Add a Movies library at `/media` with internet metadata providers disabled. Let the initial scan finish.
2. Play **Playback Baseline** for H.264/AAC in MP4. Switch between the English and Spanish audio tracks and turn on the external English text subtitle. The preview has a generated picture and two tones.
3. Use **Playback Alternate** for H.264/FLAC in MKV. Playback negotiation depends on client capabilities. Lower the playback quality to exercise server transcoding. To check for remux, enable **Always force transcode** in a disposable Desktop profile, then play **Playback Baseline** at a high bitrate. Inspect the server's `FFmpeg.Remux` log for both video and audio set to `copy`. The Web session can label an HLS remux as `Transcode`.
4. For a generated VobSub sample, install `spumux` (from dvdauthor) and ImageMagick with the DejaVu Sans font, then run `bash dev/compat/prepare-graphical.sh`. Rescan the library and select the English subtitle on **Playback Graphical**. It displays a bitmap caption near the bottom during the first 12 seconds. A licensed PGS sample can be tested separately.
5. Sign in from a second client to check remote control and SyncPlay. For SyncPlay, create a group in one client, join from the other, and start **Playback Baseline**. Confirm both players advance, then pause and resume the group. Leave and rejoin to check recovery. Record results with the Desktop build revision and server version.
6. In Server 12's modern Movies view, filter by Spanish audio or English subtitles. **Playback Baseline** should remain visible and **Playback English Only**, which has just an English audio track, should be excluded.

The loopback lab is suitable for connection and playback checks. Cast needs a receiver-reachable server address with appropriate certificate trust.

## Run the Desktop smoke check

Run from the repository root on a Linux graphical session, after trusting the lab CA and configuring the same disposable account on both fixtures. The harness also needs the Python `websocket-client` module (`python3-websocket` on Debian). It uses a local WebEngine debug connection and a temporary Desktop profile for each fixture.

```bash
python3 dev/compat/smoke-desktop.py build/src/jellyfin-desktop --username fixture-admin
python3 dev/compat/smoke-desktop.py build/src/jellyfin-desktop --username fixture-admin --quick-connect --transcode
python3 dev/compat/smoke-desktop.py build/src/jellyfin-desktop --username fixture-admin --remux
```

For a headless run, prefix the command with `xvfb-run -a dbus-run-session --` and set `QT_QPA_PLATFORM=xcb`. Add `--port` when using a nondefault proxy port. Use `--fixture jf10` or `--fixture jf12` to run against one fixture. The test prompts for the password. For scripted runs, provide a private password file with `--password-file`. Each tested fixture needs its configured account and media library.

The test verifies HTTPS navigation, sign-in, mpv playback advancing, the playback method reported by the server, and application exit. `--transcode` verifies video encoding while `--remux` verifies that both streams are copied. Use `--alternate-audio` to verify the second audio track. Use `--subtitle text` or `--subtitle graphical` to verify a selected subtitle stream. The `--close-during-playback` variant tests Linux application cleanup while playback is active. Windows driver behavior and visual subtitle rendering require separate checks.

Use `--cancel-first` to exercise retry after cancelling a connection and `--artwork` on a build that supports native artwork behind a reverse proxy. For `--remote-control`, set **Dashboard → Playback → Resume → Minimum Resume Duration** to 10 seconds on both disposable servers. The default exceeds the length of these fixtures. The test uses a second authenticated session to pause, resume, seek, and stop, then checks the saved position.

Use `--bridge` on a build with the native component export change. It checks that the Web page keeps its player and settings interfaces and that display, power, and taskbar stay off the WebChannel.

## Stop and resume

Run `docker compose -p jellyfin-compat -f dev/compat/compose.yml down` with the same environment variables. This stops the lab and keeps the fixture directory. Reuse that directory to restart with the same library and test account. Remove the test CA from the test user's trust store when finished.
