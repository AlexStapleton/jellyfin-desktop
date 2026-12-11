#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
OUTPUT_DIR="${1:-$PROJECT_ROOT/build/appimage}"

mkdir -p "$OUTPUT_DIR"

echo "Building Jellyfin Desktop AppImage..."
# Writes only the AppImage (the Dockerfile's artifact stage) to OUTPUT_DIR.
docker build \
    --target artifact \
    --output "type=local,dest=$OUTPUT_DIR" \
    -f "$SCRIPT_DIR/Dockerfile" \
    "$PROJECT_ROOT"

echo ""
echo "AppImage: $OUTPUT_DIR/JellyfinDesktop-x86_64.AppImage"
