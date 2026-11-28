#!/usr/bin/env bash
set -euo pipefail

: "${COMPAT_DIR:?Set COMPAT_DIR to your fixture data directory}"
for tool in ffmpeg ffprobe spumux convert; do
  command -v "$tool" >/dev/null
done

baseline="$COMPAT_DIR/media/Playback Baseline/Playback Baseline.mp4"
[[ -f $baseline ]] || { echo 'Run prepare.sh first.' >&2; exit 1; }
title="$COMPAT_DIR/media/Playback Graphical"
mkdir -p "$title"
if [[ -e $title/Playback\ Graphical.mkv ]]; then
  exit 0
fi

scratch=$(mktemp -d "$title/.subtitle.XXXXXX")
trap 'rm -rf "$scratch"' EXIT
# DVD bitmap subtitles support a small palette. Use solid colors and no antialiasing.
convert -size 720x480 xc:none +antialias -font DejaVu-Sans -pointsize 26 \
  -fill white -stroke black -strokewidth 1 -gravity South -annotate +0+40 \
  'Jellyfin bitmap fixture' PNG8:"$scratch/bitmap.png"
cat > "$scratch/spu.xml" <<'XML'
<subpictures format="NTSC">
  <stream>
    <spu start="00:00:05.00" end="00:00:12.00" image="bitmap.png"/>
  </stream>
</subpictures>
XML
ffmpeg -hide_banner -loglevel error -y -f lavfi -i 'color=black:size=720x480:rate=30000/1001' \
  -t 13 -target ntsc-dvd "$scratch/dvd.mpg"
(
  cd "$scratch"
  spumux -m dvd spu.xml < dvd.mpg > with-subtitle.mpg
)
ffmpeg -hide_banner -loglevel error -y -i "$baseline" -i "$scratch/with-subtitle.mpg" \
  -map 0:v -map 0:a -map 1:s:0 -metadata:s:s:0 language=eng -c copy "$scratch/graphical.mkv"
ffprobe -v error -select_streams s:0 -show_entries stream=codec_name -of csv=p=0 \
  "$scratch/graphical.mkv" | grep -x dvd_subtitle
mv "$scratch/graphical.mkv" "$title/Playback Graphical.mkv"
