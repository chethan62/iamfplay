"""Generate a first-order Ambisonics WAV: a waltz object on a figure-8 path.

One object plays a 3/4 waltz (bass on beat one, lighter chords after) while
tracing a figure-8: it swings left-right twice per 6 s and bobs up and down
at double that rate. Different motion from the orbit in make-object.py.

ACN channel order (iamf-tools' 1OA template):
  0 A0 = W   1 A1 = Y   2 A2 = Z   3 A3 = X
"""
import os

import numpy as np
import soundfile as sf

SR = 48000
SECS = 12.0
BEAT = 0.4                      # 150 bpm, 3 beats (1.2 s) per bar
N = int(SR * SECS)
t = np.arange(N) / SR

# D major waltz: bar = (bass, chord, chord), notes as MIDI pitches.
BARS = [
    (50, [66, 69]), (55, [69, 71]), (57, [69, 73]), (50, [66, 69]),
    (55, [71, 74]), (57, [73, 74]), (54, [69, 74]), (55, [71, 74]),
    (57, [73, 69]), (50, [66, 69]),
]


def pluck(freq, t0, amp):
    i0, i1 = int(t0 * SR), int(min(SECS, t0 + 0.5) * SR)
    tt = t[i0:i1] - t0
    env = np.minimum(1.0, tt / 0.015) * np.exp(-tt * 4.5)
    out = np.zeros(N)
    out[i0:i1] = np.sin(2 * np.pi * freq * tt) * env * amp
    return out


def midi_hz(m):
    return 440.0 * 2 ** ((m - 69) / 12.0)


src = np.zeros(N)
for b, (bass, chord) in enumerate(BARS):
    t0 = b * 3 * BEAT
    src += pluck(midi_hz(bass), t0, 0.85)                     # downbeat
    for k, m in enumerate(chord):                             # two light beats
        src += pluck(midi_hz(m), t0 + (1 + k) * BEAT, 0.45)

theta = np.deg2rad(95.0) * np.sin(2 * np.pi * t / 6.0)       # left-right swing
elev = np.deg2rad(35.0) * np.sin(4 * np.pi * t / 6.0)        # up-down bob

W = src / np.sqrt(2.0)
X = src * np.cos(theta) * np.cos(elev)
Y = src * np.sin(theta) * np.cos(elev)
Z = src * np.sin(elev)

out = np.stack([W, Y, Z, X], axis=1)
out *= 0.9 / np.abs(out).max()
os.makedirs("/tmp/owaltz", exist_ok=True)
sf.write("/tmp/owaltz/waltz_FOA.wav", out.astype(np.float32), SR,
         subtype="PCM_24")
print("wrote waltz_FOA.wav", out.shape, "peak %.3f" % np.abs(out).max())
