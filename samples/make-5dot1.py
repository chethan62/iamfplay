"""Generate a 5.1 WAV: an arpeggio that walks L R C Ls Rs.

Channel order matches iamf-tools' 5dot1 template:
  0 L   1 R   2 C   3 LFE   4 Ls   5 Rs
"""
import numpy as np
import soundfile as sf

SR = 48000
SECS = 12.0
N = int(SR * SECS)
t = np.arange(N) / SR
out = np.zeros((N, 6), dtype=np.float64)

# Pad across the fronts, same chord as the 7.1.4 sample.
pad = (0.16 * np.sin(2 * np.pi * 110.00 * t)
       + 0.10 * np.sin(2 * np.pi * 164.81 * t)
       + 0.07 * np.sin(2 * np.pi * 220.00 * t))
pad *= 0.75 + 0.25 * np.sin(2 * np.pi * 0.1 * t)
out[:, 0] += pad * 0.9
out[:, 1] += pad * 0.9
out[:, 2] += pad * 0.7

# Arpeggio: one plucked note per 0.4 s, cycling L -> R -> C -> Ls -> Rs.
NOTES = [440.00, 523.25, 659.25, 783.99]
ORDER = [0, 1, 2, 4, 5]
STEP = 0.4
for k in range(int(SECS / STEP)):
    t0 = k * STEP
    i0, i1 = int(t0 * SR), int((t0 + STEP) * SR)
    tt = t[i0:i1] - t0
    env = np.minimum(1.0, tt / 0.02) * np.exp(-tt * 3.0)
    note = np.sin(2 * np.pi * NOTES[k % len(NOTES)] * tt) * env * 0.5
    out[i0:i1, ORDER[k % len(ORDER)]] += note

# LFE
out[:, 3] = 0.18 * np.sin(2 * np.pi * 55.0 * t)

out *= 0.9 / np.abs(out).max()
sf.write("/tmp/s51/surround_5dot1.wav", out.astype(np.float32), SR, subtype="PCM_24")
print("wrote surround_5dot1.wav", out.shape, "peak %.3f" % np.abs(out).max())
