"""Generate a first-order Ambisonics WAV: one object orbiting the listener.

ACN channel order (what iamf-tools' 1OA template expects):
  0 A0 = W   1 A1 = Y   2 A2 = Z   3 A3 = X
"""
import numpy as np
import soundfile as sf

SR = 48000
SECS = 10.0
N = int(SR * SECS)
t = np.arange(N) / SR

# One object: a plucked arpeggio, orbiting once every 5 s at 40 deg elevation.
NOTES = [440.00, 523.25, 659.25, 783.99]
STEP = 0.5
src = np.zeros(N)
for k in range(int(SECS / STEP)):
    t0 = k * STEP
    i0, i1 = int(t0 * SR), int((t0 + STEP) * SR)
    tt = t[i0:i1] - t0
    env = np.minimum(1.0, tt / 0.02) * np.exp(-tt * 3.0)
    src[i0:i1] += np.sin(2 * np.pi * NOTES[k % len(NOTES)] * tt) * env * 0.6

theta = 2 * np.pi * t / 5.0          # azimuth, one lap per 5 s
elev = np.deg2rad(40.0)              # constant elevation

W = src / np.sqrt(2.0)
X = src * np.cos(theta) * np.cos(elev)
Y = src * np.sin(theta) * np.cos(elev)
Z = src * np.sin(elev)

out = np.stack([W, Y, Z, X], axis=1)
out *= 0.9 / np.abs(out).max()
sf.write("/tmp/object/object_FOA.wav", out.astype(np.float32), SR, subtype="PCM_24")
print("wrote object_FOA.wav", out.shape, "peak %.3f" % np.abs(out).max())
