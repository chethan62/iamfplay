#!/usr/bin/env bash
# Conformance check: decode a libiamf test vector (raw OBU and both MP4
# layouts) and compare against the reference render. Fails if either input
# path drifts. Followed by seek and pause checks.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
tests=${1:-$here/../libiamf/tests}
ref=$tests/test_000000_3_rendered_id_42_sub_mix_0_layout_0.wav

for vec in test_000000_3.iamf test_000000_3_f.mp4 test_000000_3_s.mp4; do
  out=$(mktemp --suffix=.wav)
  "$here/build/iamfplay" "$tests/$vec" --rate 16000 --out "$out" 2>/dev/null
  python3 - "$out" "$ref" "$vec" <<'EOF'
import sys, numpy as np, soundfile as sf
a, ra = sf.read(sys.argv[1], dtype='float64', always_2d=True)
b, rb = sf.read(sys.argv[2], dtype='float64', always_2d=True)
assert (a.shape, ra) == (b.shape, rb), f"shape/rate {a.shape}@{ra} != {b.shape}@{rb}"
snr = 10*np.log10(np.sum(b**2)/max(np.sum((a-b)**2), 1e-30))
print(f"{sys.argv[3]:24s} SNR {snr:6.1f} dB")
assert snr > 100, "decode does not match the conformance render"
EOF
  rm -f "$out"
done

# Seek: --start must land on the frame at that time. test_000003's audio is
# not periodic, so a wrong offset shows up as SNR loss.
for vec in test_000003_s.mp4 test_000003_f.mp4; do
  [ -f "$tests/$vec" ] || { echo "missing test vector: $tests/$vec"; exit 1; }
  full=$(mktemp --suffix=.wav); part=$(mktemp --suffix=.wav)
  "$here/build/iamfplay" "$tests/$vec" --out "$full" 2>/dev/null
  "$here/build/iamfplay" "$tests/$vec" --start 0.2 --out "$part" 2>/dev/null
  python3 - "$full" "$part" "$vec" <<'EOF'
import sys, numpy as np, soundfile as sf
a, ra = sf.read(sys.argv[1], dtype='float64', always_2d=True)
b, rb = sf.read(sys.argv[2], dtype='float64', always_2d=True)
off = round(0.2 * ra)
assert len(b) == len(a) - off, f"seeked length {len(b)} != {len(a) - off}"
r, g = a[off:], b
# the first frame after a seek is a decoder resync (a fade-in); the rest exact
snr = 10*np.log10(np.sum(r[2000:]**2)/max(np.sum((g[2000:]-r[2000:])**2), 1e-30))
print(f"{sys.argv[3]:24s} seek SNR {snr:6.1f} dB")
assert snr > 60, "seek landed in the wrong place"
EOF
  rm -f "$full" "$part"
done

# Raw seek (its OBU index is what makes seeking possible) and pause
# transparency, on a real sample if one is checked out.
raw=$here/samples/immersive-7.1.4.iamf
if [ -f "$raw" ]; then
  full=$(mktemp --suffix=.wav); part=$(mktemp --suffix=.wav)
  paused=$(mktemp --suffix=.wav); log=$(mktemp)
  "$here/build/iamfplay" "$raw" --out "$full" 2>/dev/null
  "$here/build/iamfplay" "$raw" --start 6 --out "$part" 2>/dev/null
  (sleep 0.05; echo p; sleep 0.4; echo p) |
    "$here/build/iamfplay" "$raw" --out "$paused" --progress 2>"$log"
  if ! grep -q PAUSED "$log" || ! grep -q RESUMED "$log"; then
    echo "pause was not applied"; exit 1
  fi
  cmp -s "$paused" "$full" || { echo "pause changed the output"; exit 1; }
  python3 - "$full" "$part" "$raw" <<'EOF'
import sys, numpy as np, soundfile as sf
a, ra = sf.read(sys.argv[1], dtype='float64', always_2d=True)
b, rb = sf.read(sys.argv[2], dtype='float64', always_2d=True)
n, off = len(b), 6 * ra
best = min(range(max(0, off - 2400), min(off + 2400, len(a) - n) + 1),
           key=lambda d: float(np.sum((b - a[d:d+n])**2)))
r = a[best:best+n]
snr = 10*np.log10(np.sum(r[ra:]**2)/max(np.sum((b[ra:]-r[ra:])**2), 1e-30))
print(f"{sys.argv[3]:24s} seek SNR {snr:6.1f} dB")
assert abs(best - off) <= 960, f"seek landed {best - off} samples off"
assert snr > 60, "raw seek drifted"
EOF
  rm -f "$full" "$part" "$paused" "$log"
fi

# mkiamf batch: a failed encode names the file and the reason.
if command -v ffmpeg >/dev/null 2>&1 && [ -x "$here/mkiamf" ]; then
  d=$(mktemp -d)
  ffmpeg -v error -y -f lavfi -i sine=duration=0.2 -ac 2 "$d/tone.wav"
  if ENC=/bin/false "$here/mkiamf" "$d" 2>"$d/log"; then
    echo "mkiamf batch should exit 1 with a dead encoder"; exit 1
  fi
  grep -qx "FAILED: $d/tone.wav :: encoder: produced nothing" "$d/log" ||
    { cat "$d/log"; echo "batch failure reason missing"; exit 1; }
  # --verbose prints the whole encoder log, not just the reason line.
  printf '#!/bin/sh\necho "enc: first line"\necho "ERROR: boom"\nexit 1\n' >"$d/enc"
  chmod +x "$d/enc"
  if ENC="$d/enc" "$here/mkiamf" --verbose "$d" 2>"$d/vlog"; then
    echo "mkiamf batch should exit 1 with a dead encoder"; exit 1
  fi
  grep -q "enc: first line" "$d/vlog" ||
    { cat "$d/vlog"; echo "--verbose did not print the encoder log"; exit 1; }
  # --verbose also shows the full ffmpeg output when the extract fails.
  mkdir -p "$d/bin"
  printf '#!/bin/sh\necho "ff: detail line" >&2\necho "bad" >&2\nexit 1\n' >"$d/bin/ffmpeg"
  chmod +x "$d/bin/ffmpeg"
  if PATH="$d/bin:$PATH" "$here/mkiamf" -v "$d" 2>"$d/flog"; then
    echo "mkiamf should fail when ffmpeg fails"; exit 1
  fi
  grep -q "ff: detail line" "$d/flog" ||
    { cat "$d/flog"; echo "--verbose did not print ffmpeg output"; exit 1; }
  # Real corrupt file (no shims): ffprobe sees the audio stream, ffmpeg fails.
  # A WAV whose fmt chunk claims 65 channels does it - ffmpeg refuses the PCM.
  mkdir -p "$d/bad"
  python3 - "$d/tone.wav" "$d/bad/bad65.wav" <<'EOF'
import sys
d = bytearray(open(sys.argv[1], 'rb').read())
fmt = d.find(b'fmt ')
assert fmt > 0 and d[:4] == b'RIFF' and d[fmt + 8:fmt + 10] == b'\x01\x00'
d[fmt + 10:fmt + 12] = (65).to_bytes(2, 'little')
open(sys.argv[2], 'wb').write(d)
EOF
  if "$here/mkiamf" -v "$d/bad" 2>"$d/rlog"; then
    echo "mkiamf should fail on the 65-channel wav"; exit 1
  fi
  grep -q "mkiamf: ffmpeg output for $d/bad/bad65.wav:" "$d/rlog" &&
    grep -q "Invalid PCM packet" "$d/rlog" &&
    grep -q "FAILED: $d/bad/bad65.wav :: ffmpeg extract:" "$d/rlog" || {
    cat "$d/rlog"
    echo "real corrupt-file verbose log missing"
    exit 1
  }
  rm -rf "$d"
fi
echo PASS
