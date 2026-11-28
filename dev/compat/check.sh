#!/usr/bin/env bash
set -euo pipefail

: "${COMPAT_DIR:?Set COMPAT_DIR to your fixture data directory}"
port="${COMPAT_PORT:-18443}"

check() {
  local path=$1 version=$2 base response
  base="https://localhost:$port/$path"
  response=$(curl --noproxy localhost --fail --silent --show-error --max-time 10 \
    --retry 60 --retry-delay 2 --retry-max-time 120 --retry-connrefused \
    --cacert "$COMPAT_DIR/tls/ca.pem" "$base/System/Info/Public")
  python3 -c 'import json, sys
response = json.load(sys.stdin)
expected = sys.argv[1]
actual = response.get("Version")
if actual != expected or not response.get("Id"):
    sys.exit(f"Expected Jellyfin {expected} with a server ID, got {actual!r}.")
print(f"{actual} public info OK")' "$version" <<< "$response"
  curl --noproxy localhost --fail --silent --show-error --location --max-time 10 \
    --cacert "$COMPAT_DIR/tls/ca.pem" "$base/web/index.html" -o /dev/null
  printf '%s Web responds through /%s\n' "$version" "$path"
}

check jf12 12.4.0
check jf10 10.11.11
