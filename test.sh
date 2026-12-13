#!/usr/bin/env bash
# Conformance check: decode a libiamf test vector (raw OBU and both MP4
# layouts) and compare against the reference render. Fails if either input
# path drifts.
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
echo PASS
