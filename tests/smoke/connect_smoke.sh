#!/usr/bin/env bash
# End-to-end smoke tests: start the real app against a fake Jellyfin server
# (fake_server.py) and check what it loads from its log.
#
# Usage: connect_smoke.sh <path-to-jellyfin-desktop> [scenario...]
#
# Runs every scenario when none is named. Needs an X display (run it under
# `xvfb-run -a`), python3 and openssl. Environment:
#   SMOKE_TIMEOUT  seconds to wait for each expected log line (default 60)
#   SMOKE_PORT     port for the fake server (default 0: pick a free one)
#   SMOKE_KEEP=1   keep the work directory (logs, config) afterwards
#   SMOKE_SHOT_DIR save screenshots there (needs ImageMagick's import)
#
# To add a scenario, write a scenario_<name> function below and add <name> to
# ALL_SCENARIOS. The helpers give each scenario its own config directory, app
# log and system-browser log.

set -euo pipefail

ALL_SCENARIOS=(connect sso bridge insecure reset updates loadfail windowsize raise webflags)

APP="${1:?usage: connect_smoke.sh <path-to-jellyfin-desktop> [scenario...]}"
shift
SCENARIOS=("$@")
if [[ ${#SCENARIOS[@]} -eq 0 ]]; then
  SCENARIOS=("${ALL_SCENARIOS[@]}")
fi

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TIMEOUT="${SMOKE_TIMEOUT:-60}"

if [[ ! -x "$APP" ]]; then
  echo "error: $APP is not an executable" >&2
  exit 2
fi
if [[ -z "${DISPLAY:-}" ]]; then
  echo "error: no DISPLAY; run under xvfb-run -a" >&2
  exit 2
fi

WORK="$(mktemp -d "${TMPDIR:-/tmp}/jd-smoke.XXXXXX")"
SERVER_PID=""
APP_PID=""

# Stop a process group started with setsid: TERM, then KILL after 10 s. The app
# runs in its own group so QtWebEngineProcess children go with it.
stop_group() {
  local pid="$1" i
  [[ -n "$pid" ]] || return 0
  kill -TERM -- "-$pid" 2>/dev/null || return 0
  for ((i = 0; i < 20; i++)); do
    kill -0 -- "-$pid" 2>/dev/null || break
    sleep 0.5
  done
  kill -KILL -- "-$pid" 2>/dev/null || true
  wait "$pid" 2>/dev/null || true
}

cleanup() {
  local pid
  # Scenarios run in subshells; stop any app they left behind.
  if [[ -f "$WORK/app.pids" ]]; then
    while read -r pid; do
      stop_group "$pid"
    done < "$WORK/app.pids"
  fi
  stop_group "$SERVER_PID"
  SERVER_PID=""
  if [[ "${SMOKE_KEEP:-0}" == 1 ]]; then
    echo "Kept work directory $WORK"
  else
    rm -rf "$WORK"
  fi
}
trap cleanup EXIT
trap 'exit 130' INT TERM

# Keep the app away from the user's own config, sockets and session.
# UniqueApplication's socket lives in XDG_RUNTIME_DIR, so a running app
# elsewhere doesn't swallow this one. A session bus address that doesn't exist
# stops libdbus from auto-launching a bus that would outlive the test.
mkdir -p "$WORK/home" "$WORK/bin" "$WORK/run"
chmod 700 "$WORK/run"
export HOME="$WORK/home"
export XDG_CONFIG_HOME="$WORK/home/.config"
export XDG_CACHE_HOME="$WORK/home/.cache"
export XDG_DATA_HOME="$WORK/home/.local/share"
export XDG_RUNTIME_DIR="$WORK/run"
export DBUS_SESSION_BUS_ADDRESS="unix:path=$WORK/run/no-session-bus"
unset XDG_CURRENT_DESKTOP DESKTOP_SESSION KDE_FULL_SESSION GNOME_DESKTOP_SESSION_ID WAYLAND_DISPLAY
export QT_QPA_PLATFORM=xcb
export QTWEBENGINE_DISABLE_SANDBOX="${QTWEBENGINE_DISABLE_SANDBOX:-1}"
export QTWEBENGINE_CHROMIUM_FLAGS="${QTWEBENGINE_CHROMIUM_FLAGS:---disable-gpu}"
export LIBGL_ALWAYS_SOFTWARE="${LIBGL_ALWAYS_SOFTWARE:-1}"

# Anything the app hands to the system browser lands in $BROWSER_LOG instead.
BROWSER_LOG="$WORK/browser.log"
: > "$BROWSER_LOG"
for tool in xdg-open gio kde-open kde-open5 gnome-open x-www-browser sensible-browser; do
  cat > "$WORK/bin/$tool" <<EOF
#!/bin/sh
echo "$tool \$*" >> "$BROWSER_LOG"
EOF
  chmod +x "$WORK/bin/$tool"
done
export PATH="$WORK/bin:$PATH"
export BROWSER="$WORK/bin/xdg-open"

log() { echo "[smoke] $*"; }

# --- fake server -------------------------------------------------------------

SERVER_URL=""
SERVER_TLS_URL=""
start_server() {
  local i port=""
  openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=localhost \
    -keyout "$WORK/key.pem" -out "$WORK/cert.pem" 2> /dev/null
  cat "$WORK/key.pem" "$WORK/cert.pem" > "$WORK/tls.pem"
  setsid python3 -I "$HERE/fake_server.py" "${SMOKE_PORT:-0}" "$WORK/tls.pem" \
    > "$WORK/server.out" 2> "$WORK/server.log" &
  SERVER_PID=$!
  for ((i = 0; i < 40; i++)); do
    port="$(sed -n 's/^LISTENING \([0-9]*\)$/\1/p' "$WORK/server.out")"
    [[ -n "$port" ]] && break
    kill -0 "$SERVER_PID" 2>/dev/null || break
    sleep 0.25
  done
  if [[ -z "$port" ]]; then
    log "fake server did not start"
    cat "$WORK/server.log" >&2
    return 1
  fi
  SERVER_URL="http://127.0.0.1:$port/"
  SERVER_TLS_URL="https://127.0.0.1:$(sed -n 's/^LISTENING-TLS \([0-9]*\)$/\1/p' "$WORK/server.out")/"
  log "fake server at $SERVER_URL"
}

# --- app helpers -------------------------------------------------------------
# Each scenario uses $WORK/<scenario>/: config/ (--config-dir) and app.log.

APP_LOG=""
CONFIG_DIR=""

# All the app's log output: its stdout/stderr and the log files in its profile.
app_logs() {
  cat "$APP_LOG" 2>/dev/null || true
  find "$CONFIG_DIR" -name '*.log' -type f -exec cat {} + 2>/dev/null || true
}

# start_app <log file> [app args...]
start_app() {
  APP_LOG="$1"
  shift
  setsid "$APP" --config-dir "$CONFIG_DIR" "$@" > "$APP_LOG" 2>&1 &
  APP_PID=$!
  echo "$APP_PID" >> "$WORK/app.pids"
}

stop_app() {
  stop_group "$APP_PID"
  APP_PID=""
}

# Fails when anything went to the system browser or the app said it would.
check_no_external_open() {
  if [[ -s "$BROWSER_LOG" ]]; then
    log "FAIL: the app opened the system browser:"
    sed 's/^/    /' "$BROWSER_LOG"
    return 1
  fi
  if app_logs | grep "Opening link to another site" > /dev/null; then
    log "FAIL: the app sent a page to the system browser:"
    app_logs | grep "Opening link to another site" | sed 's/^/    /'
    return 1
  fi
}

# Print what every thread of the app is doing, to tell a frozen app from a slow
# one. Needs gdb, and sudo where attaching to other processes is restricted.
dump_stacks() {
  local as_root=()
  if ! command -v gdb > /dev/null; then
    log "gdb not found; no thread stacks"
    return 0
  fi
  if ((EUID != 0)) && sudo -n true 2>/dev/null; then
    as_root=(sudo -n)
  fi
  echo "----- app threads -----"
  "${as_root[@]}" timeout -k 5 60 gdb -p "$APP_PID" -batch \
    -ex "set debuginfod enabled off" -ex "thread apply all backtrace 25" 2>&1 |
    grep -E '^(Thread|#)|ptrace' || true
}

# wait_for_log <fixed string>: waits up to $TIMEOUT s for the line, failing
# early if the app exits or something is sent to the system browser.
wait_for_log() {
  local text="$1" deadline=$((SECONDS + TIMEOUT))
  while ((SECONDS < deadline)); do
    if app_logs | grep -F -- "$text" > /dev/null; then
      log "seen: $text"
      return 0
    fi
    check_no_external_open || return 1
    if ! kill -0 "$APP_PID" 2>/dev/null; then
      log "FAIL: the app exited while waiting for: $text"
      return 1
    fi
    sleep 0.5
  done
  log "FAIL: timed out after ${TIMEOUT}s waiting for: $text"
  dump_stacks
  return 1
}

# new_config <scenario> <saved server URL>: first run with an empty config
# dir writes the default config; then save the server the way the app does
# after a successful connect (sections.main.userWebClient).
new_config() {
  local dir="$WORK/$1" url="$2" conf
  mkdir -p "$dir"
  CONFIG_DIR="$dir/config"
  start_app "$dir/first-run.log" --log-level debug
  wait_for_log "WebEngineLoadRequest success: qrc:///web-client/extension/find-webclient.html"
  stop_app
  conf="$(find "$CONFIG_DIR" -name jellyfin-desktop.conf -type f | head -n 1)"
  if [[ -z "$conf" ]]; then
    log "FAIL: the first run wrote no jellyfin-desktop.conf under $CONFIG_DIR"
    return 1
  fi
  python3 -I - "$conf" "$url" <<'PY'
import json, sys
path, url = sys.argv[1], sys.argv[2]
with open(path) as f:
    conf = json.load(f)
conf.setdefault("sections", {}).setdefault("main", {})["userWebClient"] = url
with open(path, "w") as f:
    json.dump(conf, f, indent=4)
PY
  log "saved server $url in the config"
}

# Print the logs of a failed scenario.
dump_logs() {
  echo "----- app log (last 80 lines) -----"
  app_logs | tail -n 80
  echo "----- fake server requests -----"
  cat "$WORK/server.log" 2>/dev/null || true
  echo "----- system browser -----"
  cat "$BROWSER_LOG"
  echo "-----"
}

# --- scenarios -------------------------------------------------------------
# Each runs in its own subshell with set -e: any failing command fails it.
# They share the fake server; $BROWSER_LOG is emptied before each. Use
# new_config for a fresh config directory.

# With a saved server, the start page connects and the app shows the server's
# page in the app, not in the system browser (the fork.3 regression).
scenario_connect() {
  new_config connect "$SERVER_URL"
  : > "$BROWSER_LOG"
  start_app "$WORK/connect/app.log" --log-level debug
  wait_for_log "WebEngineLoadRequest success: $SERVER_URL"
  wait_for_log "SMOKE-PAGE-LOADED $SERVER_URL"
  # Give a late hand-off to the system browser a moment to show up.
  sleep 2
  check_no_external_open
  stop_app
}

# SSO: the server redirects to an identity provider on another origin, which
# sends the user back to the server with a script. The return must stay in the
# app window (regression in fork.3 to fork.5).
scenario_sso() {
  new_config sso "${SERVER_URL}#sso"
  : > "$BROWSER_LOG"
  start_app "$WORK/sso/app.log" --log-level debug
  wait_for_log "SMOKE-IDP-LOADED"
  wait_for_log "SMOKE-PAGE-LOADED ${SERVER_URL}sso/return?code=1"
  sleep 2
  check_no_external_open
  stop_app
}

# Only the server's pages reach the app's native objects and script. The server redirects to
# another site, which keeps asking for them, also while the view goes back to the server and
# when the user returns with Back. On the server they work each time, and still do after a
# navigation to another site that never completes.
scenario_bridge() {
  local all="objects=cast,input,player,settings,system,window signals=yes"
  new_config bridge "${SERVER_URL}#bridge"
  : > "$BROWSER_LOG"
  start_app "$WORK/bridge/app.log" --log-level debug
  wait_for_log "SMOKE-BRIDGE begin $all"
  wait_for_log "SMOKE-BRIDGE after-204 $all"
  wait_for_log "SMOKE-BRIDGE other-site channel yes"
  wait_for_log "SMOKE-BRIDGE return $all"
  wait_for_log "SMOKE-BRIDGE back channel yes"
  wait_for_log "SMOKE-BRIDGE done $all"
  # Checked once everything ran: these lines report what the pages reached until they closed.
  wait_for_log "SMOKE-BRIDGE other-site script=none objects=none"
  wait_for_log "SMOKE-BRIDGE back script=none objects=none"
  wait_for_log "SMOKE-BRIDGE frame script=none objects=none"
  check_no_external_open
  stop_app
}

# A page loaded over HTTPS may not run a script that comes over HTTP. Chromium trusts HTTP on
# this computer, so the script's address needs another name.
scenario_insecure() {
  local port="${SERVER_URL##*:}"
  new_config insecure "${SERVER_TLS_URL}#insecure=http://insecure.test:${port%/}/"
  set_main '{"ignoreSSLErrors": true}'   # the test certificate is self-signed
  : > "$BROWSER_LOG"
  export QTWEBENGINE_CHROMIUM_FLAGS="$QTWEBENGINE_CHROMIUM_FLAGS --host-resolver-rules=\"MAP insecure.test 127.0.0.1\""
  start_app "$WORK/insecure/app.log" --log-level debug
  wait_for_log "SMOKE-PAGE-LOADED $SERVER_TLS_URL"
  wait_for_log "SMOKE-INSECURE-DONE refused"
  if app_logs | grep "SMOKE-INSECURE-RAN" > /dev/null; then
    log "FAIL: the script from HTTP ran"
    return 1
  fi
  stop_app
}

# Reset Saved Server: the server page calls showServerSelection. The start page
# must stay on the server list instead of connecting to the old server again.
scenario_reset() {
  local conf loads
  new_config reset "${SERVER_URL}#reset"
  : > "$BROWSER_LOG"
  start_app "$WORK/reset/app.log" --log-level debug
  wait_for_log "SMOKE-RESET-CALLED"
  # Wait for the chooser to load again after the reset.
  local deadline=$((SECONDS + TIMEOUT))
  until (($(grep -c "WebEngineLoadRequest success: qrc:///web-client/extension/find-webclient.html" "$APP_LOG" || true) >= 2)); do
    if ((SECONDS >= deadline)); then
      log "FAIL: the server list did not load again after the reset"
      return 1
    fi
    sleep 0.5
  done
  # Give a wrong auto-connect time to happen.
  sleep 4
  # Count in the app's stdout only: app_logs also includes the profile log file,
  # which repeats every line.
  loads="$(grep -c "SMOKE-PAGE-LOADED" "$APP_LOG" || true)"
  if ((loads != 1)); then
    log "FAIL: the server page loaded $loads times; after the reset it must not load again"
    return 1
  fi
  conf="$(find "$CONFIG_DIR" -name jellyfin-desktop.conf -type f | head -n 1)"
  if ! python3 -I -c 'import json,sys; sys.exit(json.load(open(sys.argv[1]))["sections"]["main"].get("userWebClient") != "")' "$conf"; then
    log "FAIL: the saved server was not cleared"
    return 1
  fi
  check_no_external_open
  stop_app
}

# Client Settings has an Updates section with the app's version. Where the
# build checks for updates, Check for updates asks GitHub; its answer is
# logged, not judged (the network may be unavailable).
scenario_updates() {
  local version
  version="$(tr -d '[:space:]' < "$HERE/../../VERSION")"
  new_config updates "${SERVER_URL}#updates"
  : > "$BROWSER_LOG"
  start_app "$WORK/updates/app.log" --log-level debug
  wait_for_log "SMOKE-UPDATES-VERSION Version $version"
  if grep -q "SMOKE-UPDATES-MISSING" "$APP_LOG"; then
    log "FAIL: Client Settings has no Updates section"
    return 1
  fi
  local deadline=$((SECONDS + TIMEOUT))
  until grep -qE "SMOKE-UPDATES-(CHECKED|NO-CHECK)" "$APP_LOG"; do
    if ((SECONDS >= deadline)); then
      log "FAIL: the Updates section did not finish"
      return 1
    fi
    sleep 0.5
  done
  grep -oE "SMOKE-UPDATES-(VERSION|INITIAL|CHECKED|NO-CHECK).*" "$APP_LOG" | sort -u | while read -r line; do log "$line"; done
  # Only the buttons that apply may show (Jellyfin's button style once kept
  # all three visible in every state).
  if grep -q "SMOKE-UPDATES-CHECKED You have the newest version" "$APP_LOG" &&
     ! grep -q "SMOKE-UPDATES-CHECKED You have the newest version. | buttons: Check for updates$" "$APP_LOG"; then
    log "FAIL: buttons that do not apply are shown"
    return 1
  fi
  # Keyboard use of the dialog: focus starts inside, survives a change,
  # and Escape closes it.
  wait_for_log "SMOKE-SETTINGS-ESCAPE"
  grep -oE "SMOKE-SETTINGS-[A-Z-]+ .*" "$APP_LOG" | sort -u | while read -r line; do log "$line"; done
  if ! grep -q "SMOKE-SETTINGS-FOCUS inside" "$APP_LOG"; then
    log "FAIL: focus did not start in the settings dialog"
    return 1
  fi
  if grep -q "SMOKE-SETTINGS-KEEPS-FOCUS no$" "$APP_LOG"; then
    log "FAIL: changing a setting lost keyboard focus"
    return 1
  fi
  if ! grep -q "SMOKE-SETTINGS-ESCAPE closed" "$APP_LOG"; then
    log "FAIL: Escape did not close the settings dialog"
    return 1
  fi
  check_no_external_open
  stop_app
}

# A page that cannot be loaded (the server dropped the connection) shows the
# app's error panel.
scenario_loadfail() {
  new_config loadfail "${SERVER_URL}#loadfail"
  : > "$BROWSER_LOG"
  start_app "$WORK/loadfail/app.log" --log-level debug
  wait_for_log "WebEngineLoadRequest failure: ${SERVER_URL}loadfail"
  wait_for_log "Showing the page load error"
  if [[ -n "${SMOKE_SHOT_DIR:-}" ]] && command -v import > /dev/null; then
    sleep 1
    import -window root "$SMOKE_SHOT_DIR/loadfail.png" || true
  fi
  check_no_external_open
  stop_app
}

# A saved window size survives a launch in which the user does not resize the
# window. It used to be deleted, so the next launch came up at the default size.
scenario_windowsize() {
  local storage saved
  new_config windowsize "$SERVER_URL"
  storage="$(find "$CONFIG_DIR" -name storage.json -type f | head -n 1)"
  if [[ -z "$storage" ]]; then
    log "FAIL: the first run wrote no storage.json under $CONFIG_DIR"
    return 1
  fi
  # The keys carry the screen size; take their prefix from the app's log.
  local prefix
  prefix="$(sed -n 's/.*loadGeometry: sizeWidthKey= "\(.*\)Width".*/\1/p' "$APP_LOG" | head -n 1)"
  [[ -n "$prefix" ]] || { log "FAIL: no window size key in the log"; return 1; }
  python3 -I - "$storage" "$prefix" <<'PY'
import json, sys
path, prefix = sys.argv[1], sys.argv[2]
with open(path) as f:
    conf = json.load(f)
state = conf.setdefault("sections", {}).setdefault("state", {})
state[prefix + "Width"], state[prefix + "Height"] = 1000, 640
with open(path, "w") as f:
    json.dump(conf, f, indent=4)
PY
  start_app "$WORK/windowsize/app.log" --log-level debug
  wait_for_log "loadGeometryRect: read width= 1000 height= 640"
  wait_for_log "SMOKE-PAGE-LOADED"
  # The app saves its window state when it quits.
  stop_app
  saved="$(python3 -I -c 'import json,sys; s=json.load(open(sys.argv[1]))["sections"]["state"]; print(s.get(sys.argv[2]+"Width"), s.get(sys.argv[2]+"Height"))' "$storage" "$prefix")"
  log "saved size after an untouched launch: $saved"
  if [[ "$saved" != "1000 640" ]]; then
    log "FAIL: the saved window size was lost"
    return 1
  fi
}

# Starting the app again while it is fullscreen raises the running window and
# keeps it fullscreen.
scenario_raise() {
  new_config raise "$SERVER_URL"
  start_app "$WORK/raise/app.log" --log-level debug --fullscreen
  wait_for_log "SMOKE-PAGE-LOADED"
  # The second launch hands over to the running app and exits.
  if ! timeout "$TIMEOUT" "$APP" --config-dir "$CONFIG_DIR" > "$WORK/raise/second.log" 2>&1; then
    log "FAIL: the second launch did not hand over to the running app"
    return 1
  fi
  sleep 2
  # The app goes fullscreen before it logs visibility changes, so leaving
  # fullscreen is the first change it would log.
  if grep "onVisibilityChanged: visibility= QWindow::Windowed" "$APP_LOG"; then
    log "FAIL: the second launch took the window out of fullscreen"
    return 1
  fi
  stop_app
}

# Record the Chromium flags the app starts its web engine with: a wrapper
# around the engine's helper program writes them to $1. (/proc/<pid>/environ does
# not work: the helpers overwrite it with their process title.)
record_chromium_flags() {
  local pid helper
  start_app "$WORK/helper.log" --log-level debug
  wait_for_log "SMOKE-PAGE-LOADED"
  pid="$(pgrep -g "$APP_PID" QtWebEngine | head -n 1)"
  helper="$(readlink "/proc/$pid/exe")"
  stop_app
  cat > "$WORK/bin/webengine-helper" <<EOF
#!/bin/sh
printf '%s\\n' "\$QTWEBENGINE_CHROMIUM_FLAGS" >> "$1"
exec "$helper" "\$@"
EOF
  chmod +x "$WORK/bin/webengine-helper"
  export QTWEBENGINEPROCESS_PATH="$WORK/bin/webengine-helper"
}

# set_main <JSON object>: merge settings into the saved config's main section;
# null removes a setting, as if it had never been saved.
set_main() {
  python3 -I - "$(find "$CONFIG_DIR" -name jellyfin-desktop.conf -type f | head -n 1)" "$1" <<'PY'
import json, sys
with open(sys.argv[1]) as f:
    conf = json.load(f)
main = conf["sections"]["main"]
main.update(json.loads(sys.argv[2]))
for key in [k for k, v in main.items() if v is None]:
    del main[key]
with open(sys.argv[1], "w") as f:
    json.dump(conf, f, indent=4)
PY
}

# expect_flags <settings JSON> <GPU and zoom flags the app must add, in order>
expect_flags() {
  local flags got deadline=$((SECONDS + TIMEOUT))
  set_main "$1"
  : > "$WORK/webflags/flags"
  start_app "$WORK/webflags/app.log" --log-level debug
  # Only this run's output: the profile's log files also hold earlier runs.
  until grep -q "SMOKE-PAGE-LOADED" "$APP_LOG"; do
    if ((SECONDS >= deadline)); then
      log "FAIL: the page did not load with $1"
      return 1
    fi
    sleep 0.5
  done
  stop_app
  flags="$(head -n 1 "$WORK/webflags/flags")"
  if [[ "$flags" != *" $QTWEBENGINE_CHROMIUM_FLAGS" ]]; then
    log "FAIL: the user's flags are not last: $flags"
    return 1
  fi
  # Leave out the flags this test itself put in the environment.
  got="$(grep -oE -- '--((en|dis)able-gpu[a-z-]*|disable-pinch)' <<< "${flags% "$QTWEBENGINE_CHROMIUM_FLAGS"}" | paste -sd' ' || true)"
  log "$1 -> ${got:-no flags}"
  if [[ "$got" != "$2" ]]; then
    log "FAIL: expected: ${2:-no flags}"
    return 1
  fi
}

# Client Settings' GPU settings for the web interface become Chromium flags;
# their defaults add none, also when they are not in the config yet (the first
# launch, or the first after an upgrade). The same goes for Allow Browser Zoom,
# which used to turn pinch-to-zoom off for such a launch.
scenario_webflags() {
  new_config webflags "$SERVER_URL"
  record_chromium_flags "$WORK/webflags/flags"
  expect_flags '{"webGpuAcceleration": null, "webGpuCompositing": null, "webGpuRasterization": null, "allowBrowserZoom": null}' ''
  expect_flags '{}' ''
  expect_flags '{"webGpuCompositing": false, "webGpuRasterization": "disabled"}' \
    '--disable-gpu-rasterization --disable-gpu-compositing'
  expect_flags '{"webGpuAcceleration": false}' '--disable-gpu'
  expect_flags '{"webGpuAcceleration": true, "webGpuCompositing": true, "webGpuRasterization": "default", "allowBrowserZoom": false}' \
    '--disable-pinch'
  expect_flags '{"allowBrowserZoom": true}' ''
}

# --- main ------------------------------------------------------------------

start_server
failed=()
for scenario in "${SCENARIOS[@]}"; do
  if ! declare -F "scenario_$scenario" > /dev/null; then
    log "unknown scenario: $scenario (have: ${ALL_SCENARIOS[*]})"
    exit 2
  fi
  log "=== $scenario"
  : > "$BROWSER_LOG"
  # A subshell, not an `if`, so set -e still applies inside the scenario; its
  # EXIT trap prints the logs on failure and stops the scenario's app.
  set +e
  (
    set -e
    trap 'rc=$?; if ((rc != 0)); then dump_logs; fi; stop_app' EXIT
    "scenario_$scenario"
  )
  rc=$?
  set -e
  if ((rc == 0)); then
    log "PASS: $scenario"
  else
    failed+=("$scenario")
  fi
done

if [[ ${#failed[@]} -gt 0 ]]; then
  log "FAILED: ${failed[*]}"
  exit 1
fi
log "all passed: ${SCENARIOS[*]}"
