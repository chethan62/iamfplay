#!/bin/bash
# Build a 5.1 trailer sample from a video file you own.
#
#   ./make-trailer.sh movie.mkv [start_seconds] [duration]
#
# Writes samples/trailer-5.1.iamf. The result is NOT committed: it is
# somebody's copyrighted audio, so it stays on your machine. The package
# installs it only if it is present when you build.
set -euo pipefail

src=${1:?usage: make-trailer.sh <video> [start] [duration]}
start=${2:-0}
dur=${3:-40}

here=$(cd "$(dirname "$0")" && pwd)
tools=${IAMF_TOOLS:-$HOME/Documents/iamf/iamf-tools}
enc=${ENC:-$tools/build/src/build-iamf/encoder_main}
tpl=$tools/iamf/cli/textproto_templates/5dot1_opus.textproto

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

ffmpeg -hide_banner -loglevel error -ss "$start" -t "$dur" -i "$src" \
  -map 0:a:0 -c:a pcm_s24le -ac 6 -ar 48000 "$work/trailer_5dot1.wav"

sed -e 's/TEMPLATE/trailer/g' "$tpl" > "$work/trailer.textproto"
"$enc" --user_metadata_filename="$work/trailer.textproto" \
       --input_wav_directory="$work" \
       --output_iamf_directory="$work" >/dev/null

install -m644 "$work/trailer.iamf" "$here/trailer-5.1.iamf"
echo "wrote $here/trailer-5.1.iamf ($(du -h "$here/trailer-5.1.iamf" | cut -f1))"
