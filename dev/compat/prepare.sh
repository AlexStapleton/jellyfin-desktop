#!/usr/bin/env bash
set -euo pipefail

: "${COMPAT_DIR:?Set COMPAT_DIR to an absolute disposable data directory outside the checkout}"
if [[ $COMPAT_DIR != /* ]]; then
  echo "COMPAT_DIR must be absolute." >&2
  exit 1
fi
command -v ffmpeg >/dev/null
command -v openssl >/dev/null

mkdir -p "$COMPAT_DIR"/{jf10/config,jf12/config,media,tls}

for instance in jf10 jf12; do
  config="$COMPAT_DIR/$instance/config/network.xml"
  if [[ ! -e $config ]]; then
    printf '<NetworkConfiguration><BaseUrl>/%s</BaseUrl></NetworkConfiguration>\n' "$instance" > "$config"
  fi
done

tls="$COMPAT_DIR/tls"
if [[ ! -e $tls/ca.pem && ! -e $tls/server.pem && ! -e $tls/server.key ]]; then
  (
    umask 077
    openssl req -x509 -newkey rsa:2048 -sha256 -days 30 -nodes \
      -subj '/CN=Jellyfin Compatibility Test CA' \
      -addext 'basicConstraints=critical,CA:TRUE' \
      -addext 'keyUsage=critical,keyCertSign,cRLSign' \
      -addext 'subjectKeyIdentifier=hash' \
      -keyout "$tls/ca.key" -out "$tls/ca.pem"
    openssl req -new -newkey rsa:2048 -nodes -subj '/CN=localhost' \
      -keyout "$tls/server.key" -out "$tls/server.csr"
    printf '%s\n' 'subjectAltName=DNS:localhost,IP:127.0.0.1' 'extendedKeyUsage=serverAuth' \
      'basicConstraints=critical,CA:FALSE' 'keyUsage=critical,digitalSignature,keyEncipherment' \
      'authorityKeyIdentifier=keyid,issuer' > "$tls/server.ext"
    openssl x509 -req -sha256 -days 30 -in "$tls/server.csr" -CA "$tls/ca.pem" \
      -CAkey "$tls/ca.key" -CAcreateserial -extfile "$tls/server.ext" -out "$tls/server.pem"
  )
fi
openssl verify -x509_strict -CAfile "$tls/ca.pem" "$tls/server.pem"

media="$COMPAT_DIR/media"
baseline="$media/Playback Baseline"
alternate="$media/Playback Alternate"
english_only="$media/Playback English Only"
mkdir -p "$baseline" "$alternate" "$english_only"
if [[ ! -e $baseline/'Playback Baseline.mp4' ]]; then
  ffmpeg -hide_banner -loglevel error -y \
    -f lavfi -i 'testsrc2=size=640x360:rate=24' \
    -f lavfi -i 'sine=frequency=440:sample_rate=48000' \
    -f lavfi -i 'sine=frequency=660:sample_rate=48000' \
    -map 0:v -map 1:a -map 2:a -t 90 -pix_fmt yuv420p \
    -c:v libx264 -preset ultrafast -crf 25 -c:a aac \
    -metadata:s:a:0 language=eng -metadata:s:a:1 language=spa -movflags +faststart \
    "$baseline/baseline.tmp.mp4"
  mv "$baseline/baseline.tmp.mp4" "$baseline/Playback Baseline.mp4"
fi

if [[ ! -e $alternate/'Playback Alternate.mkv' ]]; then
  ffmpeg -hide_banner -loglevel error -y \
    -i "$baseline/Playback Baseline.mp4" -map 0 -c:v copy -c:a flac \
    "$alternate/alternate.tmp.mkv"
  mv "$alternate/alternate.tmp.mkv" "$alternate/Playback Alternate.mkv"
fi

if [[ ! -e $english_only/'Playback English Only.mp4' ]]; then
  ffmpeg -hide_banner -loglevel error -y \
    -i "$baseline/Playback Baseline.mp4" -map 0:v:0 -map 0:a:0 -c copy -movflags +faststart \
    "$english_only/english-only.tmp.mp4"
  mv "$english_only/english-only.tmp.mp4" "$english_only/Playback English Only.mp4"
fi

for title in 'Playback Baseline' 'Playback Alternate'; do
  if [[ ! -e $media/$title/$title.en.srt ]]; then
    printf '1\n00:00:05,000 --> 00:00:12,000\nJellyfin compatibility fixture\n' > "$media/$title/$title.en.srt"
  fi
done
