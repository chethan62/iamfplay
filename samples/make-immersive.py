"""Generate a 7.1.4 WAV: a musical arpeggio that circles the listener.

Channel order matches iamf-tools' 7dot1dot4 template:
  0 L7 1 R7 2 C 3 LFE 4 LSS7 5 RSS7 6 LRS7 7 RRS7 8 LTF4 9 RTF4 10 LTB4 11 RTB4
"""
import numpy as np
import soundfile as sf

SR = 48000
SECS = 12.0
N = int(SR * SECS)
t = np.arange(N) / SR
out = np.zeros((N, 12), dtype=np.float64)

# Horizontal ring, degrees counter-clockwise from front.
RING = [(0, 30), (1, -30), (2, 0), (4, 90), (5, -90), (6, 135), (7, -135)]
HEIGHT = [(8, 30), (9, -30), (10, 135), (11, -135)]

# --- pad: A minor, static, spread across the front three ---
pad = (0.16 * np.sin(2 * np.pi * 110.00 * t)
       + 0.10 * np.sin(2 * np.pi * 164.81 * t)
       + 0.07 * np.sin(2 * np.pi * 220.00 * t))
pad *= 0.75 + 0.25 * np.sin(2 * np.pi * 0.1 * t)          # slow swell
out[:, 0] += pad * 0.9
out[:, 1] += pad * 0.9
out[:, 2] += pad * 0.7

# --- arpeggio: one note per 0.5 s, each at the next speaker around the ring ---
NOTES = [440.00, 523.25, 659.25, 783.99]                   # A4 C5 E5 G5
STEP = 0.5
for k in range(int(SECS / STEP)):
    t0 = k * STEP
    i0, i1 = int(t0 * SR), int((t0 + STEP) * SR)
    tt = t[i0:i1] - t0
    env = np.minimum(1.0, tt / 0.02) * np.exp(-tt * 3.0)   # pluck
    note = np.sin(2 * np.pi * NOTES[k % len(NOTES)] * tt) * env * 0.45
    ch, deg = RING[k % len(RING)]
    out[i0:i1, ch] += note
    # a little spill into the neighbours so it sweeps rather than jumps
    for nch, ndeg in RING:
        if nch != ch:
            g = 0.25 * np.cos(np.deg2rad(deg - ndeg)) ** 2
            out[i0:i1, nch] += note * g

# --- height: slow shimmer alternating front/back every 3 s ---
shimmer = 0.10 * np.sin(2 * np.pi * 2093.0 * t) * (0.6 + 0.4 * np.sin(2 * np.pi * 0.25 * t))
front = (np.floor(t / 3) % 2 == 0)
for ch, deg in HEIGHT:
    is_front = deg in (30, -30)
    out[:, ch] += shimmer * (front if is_front else ~front)

# --- LFE ---
out[:, 3] = 0.18 * np.sin(2 * np.pi * 55.0 * t)

out *= 0.9 / np.abs(out).max()
sf.write("/tmp/immersive/immersive_7dot1dot4.wav", out.astype(np.float32), SR,
         subtype="PCM_24")
print("wrote immersive_7dot1dot4.wav", out.shape, "peak %.3f" % np.abs(out).max())
