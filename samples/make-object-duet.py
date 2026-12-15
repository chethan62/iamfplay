"""Generate a first-order Ambisonics WAV with two objects.

Voice 1 orbits clockwise, voice 2 counter-clockwise: two independent
objects in one scene, which is what makes it a duet.

ACN channel order (iamf-tools' 1OA template):
  0 A0 = W   1 A1 = Y   2 A2 = Z   3 A3 = X
"""
import numpy as np
import soundfile as sf

SR = 48000
SECS = 12.0
N = int(SR * SECS)
t = np.arange(N) / SR


def arpeggio(freqs, step, seed):
    """A plucked arpeggio over the block, phase-shifted by `seed`."""
    out = np.zeros(N)
    for k in range(int(SECS / step)):
        t0 = k * step + seed
        if t0 >= SECS:
            break
        i0, i1 = int(t0 * SR), int(min(SECS, t0 + step) * SR)
        tt = t[i0:i1] - t0
        env = np.minimum(1.0, tt / 0.02) * np.exp(-tt * 3.0)
        out[i0:i1] += np.sin(2 * np.pi * freqs[k % len(freqs)] * tt) * env * 0.55
    return out


def encode(src, theta, elev):
    """SN3D first-order ambisonic encoding of a point source."""
    W = src / np.sqrt(2.0)
    X = src * np.cos(theta) * np.cos(elev)
    Y = src * np.sin(theta) * np.cos(elev)
    Z = src * np.sin(elev)
    return np.stack([W, Y, Z, X], axis=1)


# Voice 1: high arpeggio, clockwise lap every 5 s, 25 deg up.
v1 = arpeggio([440.00, 523.25, 659.25, 783.99], 0.5, 0.0)
th1 = -2 * np.pi * t / 5.0
# Voice 2: low arpeggio, counter-clockwise lap every 8 s, 10 deg down.
v2 = arpeggio([220.00, 261.63, 329.63, 392.00], 0.75, 0.25)
th2 = 2 * np.pi * t / 8.0

out = encode(v1, th1, np.deg2rad(25.0)) + encode(v2, th2, np.deg2rad(-10.0))
out *= 0.9 / np.abs(out).max()
sf.write("/tmp/oduet/duet_FOA.wav", out.astype(np.float32), SR, subtype="PCM_24")
print("wrote duet_FOA.wav", out.shape, "peak %.3f" % np.abs(out).max())
