#!/usr/bin/env bash
# Check a media file for the audio timing faults that can make a Chromecast
# stop playback, around a given point in the file.
#
# Run it on the Jellyfin server, where the file and jellyfin-ffmpeg live:
#
#   bash check-stream.sh "/path/to/movie.mp4" [from_seconds] [to_seconds]
#
# Defaults to 300-420 s (5:00-7:00). It only reads the file. The test
# conversion goes to a temporary folder that is deleted at the end.
#
# What it does:
#   1. Lists source audio packets in the window whose timestamps do not
#      follow on from the previous packet (gaps, overlaps, odd durations).
#   2. Repeats the server's Direct Stream conversion for Chromecast (video
#      copied, 5.1 AAC re-encoded to stereo with libfdk_aac, 6 s fMP4 HLS
#      segments, from 0:00 as the server does) up to the end of the window,
#      and prints every muxer warning with its position in the movie.
#      Assumes, like the Black Panther job, video in stream 0:0 and 5.1
#      audio in 0:1; set VMAP=0:x / AMAP=0:y if the server log maps others.
#   3. Checks each converted segment in the window for audio packets with
#      no timestamp, or that go backwards.
set -euo pipefail

src=${1:?usage: check-stream.sh FILE [from_seconds] [to_seconds]}
from=${2:-300}
to=${3:-420}
ff=${FFMPEG:-/usr/lib/jellyfin-ffmpeg/ffmpeg}
fp=${FFPROBE:-/usr/lib/jellyfin-ffmpeg/ffprobe}
# Input streams as in the server's own command (video 0:0, 5.1 audio 0:1).
vmap=${VMAP:-0:0}
amap=${AMAP:-0:1}

[ -r "$src" ] || { echo "Cannot read $src" >&2; exit 1; }
[ -x "$ff" ] || { echo "No ffmpeg at $ff (set FFMPEG=...)" >&2; exit 1; }
[ -x "$fp" ] || { echo "No ffprobe at $fp (set FFPROBE=...)" >&2; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

mmss() { awk -v s="$1" 'BEGIN { s = s + 0; printf "%d:%05.2f", int(s / 60), s - 60 * int(s / 60) }'; }

echo "== 1. Source audio packets between $(mmss "$from") and $(mmss "$to") =="
"$fp" -v error -select_streams "${amap#0:}" -read_intervals "${from}%${to}" \
    -show_entries packet=pts_time,dts_time,duration_time -of csv=p=0 "$src" |
  awk -F, '
    # Small differences (up to 1.5 ms) are rounding, normal in files whose
    # timestamps are stored in whole milliseconds; only count them.
    function report(msg) { if (++shown <= 25) print "  " msg; else hidden++ }
    { pts = $1; dts = $2; dur = $3
      n++
      if (pts == "N/A") report(sprintf("at %s: packet has no pts", dts))
      if (n > 1 && prevdur != "") {
        d = dts - (prevdts + prevdur)
        if (d < -0.0015)      report(sprintf("at %s: goes BACK %.4f s (overlap)", dts, -d))
        else if (d > 0.005)   report(sprintf("at %s: gap of %.4f s", dts, d))
        else if (d > 0.0005 || d < -0.0005) jitter++
      }
      prevdts = dts; prevdur = dur }
    END {
      if (hidden) printf "  ... and %d more like these\n", hidden
      if (jitter) printf "  %d packets off by up to 1.5 ms (timestamp rounding; usually harmless)\n", jitter
      printf "  %d packets checked\n", n }'

echo
echo "== 2. Repeating the server conversion from 0:00 to $(mmss "$to") =="
"$ff" -hide_banner -nostats -analyzeduration 200M -probesize 1G -fflags +genpts \
    -i "file:$src" -t "$to" -map_metadata -1 -map_chapters -1 -threads 0 \
    -map "$vmap" -map "$amap" -map -0:s -codec:v:0 copy -bsf:v h264_mp4toannexb -start_at_zero \
    -codec:a:0 libfdk_aac -ab 224000 \
    -af "pan=stereo|c0=0.5*c2+0.707*c0+0.707*c4+0.5*c3|c1=0.5*c2+0.707*c1+0.707*c5+0.5*c3,volume=2" \
    -copyts -avoid_negative_ts disabled -max_muxing_queue_size 2048 \
    -f hls -max_delay 5000000 -hls_time 6 -hls_segment_type fmp4 \
    -hls_fmp4_init_filename "s-1.mp4" -start_number 0 \
    -hls_segment_filename "$tmp/s%d.mp4" -hls_playlist_type vod -hls_list_size 0 \
    -hls_segment_options movflags=+frag_discont+skip_sidx -y "$tmp/s.m3u8" \
    2> "$tmp/ffmpeg.log" || { echo "  ffmpeg failed:"; tail -20 "$tmp/ffmpeg.log"; exit 1; }
warnings=$(grep -c "out of range\|has no value\|Non-monotonic\|non monotonically" "$tmp/ffmpeg.log" || true)
echo "  $warnings warning lines in total"
# Audio in the output uses a 1/48000 time base, so dts/48000 is the position.
{ grep "out of range" "$tmp/ffmpeg.log" || true; } |
  sed -n 's/.*dts: \([0-9-]*\) in stream \([0-9]\).*/\1 \2/p' |
  awk -v f="$from" -v t="$to" '{ s = $1 / 48000
      if (s >= f - 30 && s <= t)
        printf "  stream %s warning at %d:%05.2f\n", $2, int(s / 60), s - 60 * int(s / 60) }'
{ grep -i "non.monotonic\|error" "$tmp/ffmpeg.log" || true; } | head -10 | sed 's/^/  /'

echo
echo "== 3. Converted segments covering $(mmss "$from")-$(mmss "$to") (6 s each) =="
first=$(( from / 6 ))
last=$(( to / 6 ))
for i in $(seq "$first" "$last"); do
  seg="$tmp/s$i.mp4"
  [ -f "$seg" ] || continue
  cat "$tmp/s-1.mp4" "$seg" > "$tmp/probe.mp4"
  "$fp" -v error -select_streams a:0 -show_entries packet=pts,dts -of csv=p=0 "$tmp/probe.mp4" |
    awk -F, -v seg="$i" '
      { n++
        if ($1 == "N/A") nopts++
        if (n > 1 && $2 != "N/A" && prev != "N/A" && $2 + 0 <= prev + 0) back++
        prev = $2 }
      END {
        if (nopts || back)
          printf "  segment %d (%d:%02d): %d audio packets, %d without pts, %d going backwards\n",
                 seg, int(seg * 6 / 60), (seg * 6) % 60, n, nopts, back }'
done
echo "  (segments not listed above looked fine)"
echo
echo "Reading the result: 'goes BACK' or 'gap' lines in part 1, Non-monotonic"
echo "or error lines in part 2, or segments listed in part 3 near the time the"
echo "TV stopped point at the file. Occasional 'Packet duration: -16 ... out of"
echo "range' warnings alone are millisecond rounding and are not a fault."
