#!/bin/bash
# Make the test files for the libmpv benchmark (dev/bench/README.md).
#
# Usage: make-media.sh OUTDIR
#
# Synthetic picture (ffmpeg's testsrc2 pattern) with moving grain, so the
# encoders spend bits on texture as they would on film. Bitrates are in the
# range of real releases: H.264 1080p 20 Mbit/s (Blu-ray-like), HEVC 10-bit
# 1080p 12 and 2160p 40 Mbit/s, AV1 10-bit and VP9 1080p about 8 Mbit/s
# (streaming-like). Needs ffmpeg with libx264, libx265, libsvtav1,
# libvpx-vp9 and the eac3 encoder (Ubuntu 24.04's ffmpeg has them).
set -euo pipefail
out="${1:?usage: make-media.sh OUTDIR}"
mkdir -p "$out"

src() { # size seconds
    echo "testsrc2=size=$1:rate=24:duration=$2,noise=alls=12:allf=t+u"
}
export SVT_LOG=1 # SVT-AV1: errors only
ff() { ffmpeg -hide_banner -loglevel error -y "$@"; }

ff -f lavfi -i "$(src 1920x1080 30)" -c:v libx264 -preset medium -b:v 20M -maxrate 30M -bufsize 40M \
   -pix_fmt yuv420p "$out/h264-1080p.mkv"
ff -f lavfi -i "$(src 1920x1080 30)" -c:v libx265 -preset fast -b:v 12M \
   -pix_fmt yuv420p10le -x265-params log-level=error "$out/hevc10-1080p.mkv"
ff -f lavfi -i "$(src 3840x2160 15)" -c:v libx265 -preset ultrafast -b:v 40M \
   -pix_fmt yuv420p10le -x265-params log-level=error "$out/hevc10-2160p.mkv"
ff -f lavfi -i "$(src 1920x1080 30)" -c:v libsvtav1 -preset 10 -crf 30 \
   -pix_fmt yuv420p10le "$out/av1-1080p.mkv"
ff -f lavfi -i "$(src 1920x1080 30)" -c:v libvpx-vp9 -deadline realtime -cpu-used 8 \
   -b:v 8M -pix_fmt yuv420p "$out/vp9-1080p.webm"
# 5.1 E-AC-3 at 48 kHz, 10 minutes (decoding audio is cheap: 2 minutes took
# 0.3 s); the benchmark downmixes it to stereo at 44.1 kHz, so mpv's audio
# filters run too.
ff -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=600" \
   -af "pan=5.1|c0=c0|c1=c0|c2=c0|c3=c0|c4=c0|c5=c0" \
   -c:a eac3 -b:a 640k "$out/eac3-5.1.mkv"

for f in "$out"/*; do
    printf '%s %s kbit/s\n' "$(basename "$f")" \
        "$(ffprobe -v error -show_entries format=bit_rate -of default=nw=1:nk=1 "$f" | awk '{printf "%d", $1/1000}')"
done
