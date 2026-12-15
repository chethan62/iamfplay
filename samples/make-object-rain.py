"""Generate a third-order Ambisonics WAV: rain droplets scattered in 3D.

Unlike the orbiting chime in make-object-3oa.py, every droplet is a short
band-limited noise burst at its own fixed direction, so the 16-channel
soundfield is made of many static objects around and above the listener.

ACN order: (l,m) = (0,0), (1,-1..1), (2,-2..2), (3,-3..3).
"""
import os

import numpy as np
import soundfile as sf

SR = 48000
SECS = 12.0
N = int(SR * SECS)
rng = np.random.default_rng(7)


def sh_sn3d(theta, phi):
    """Real SN3D spherical harmonics up to order 3, ACN order, shape (16,)."""
    st, ct = np.sin(theta), np.cos(theta)
    sp, cp = np.sin(phi), np.cos(phi)
    s2t, c2t = np.sin(2 * theta), np.cos(2 * theta)
    s3t = np.sin(3 * theta)

    r3_2 = np.sqrt(3.0) / 2.0
    r5_8 = np.sqrt(5.0 / 8.0)
    r15_2 = np.sqrt(15.0) / 2.0
    f31 = 3.0 / (2.0 * np.sqrt(6.0)) * (5 * sp ** 2 - 1) * cp

    return np.array([
        1.0,
        st * cp, sp, ct * cp,
        r3_2 * s2t * cp ** 2, np.sqrt(3.0) * sp * cp * st,
        (3 * sp ** 2 - 1) / 2.0, np.sqrt(3.0) * sp * cp * ct,
        r3_2 * c2t * cp ** 2,
        r5_8 * cp ** 3 * s3t, r15_2 * sp * cp ** 2 * s2t, f31 * st,
        (5 * sp ** 3 - 3 * sp) / 2.0, f31 * ct,
        r15_2 * sp * cp ** 2 * c2t, r5_8 * cp ** 3 * np.cos(3 * theta),
    ])


def droplet(fc):
    """A decaying band-limited noise burst centred on fc Hz."""
    dur = rng.uniform(0.05, 0.16)
    n = int(dur * SR)
    noise = rng.standard_normal(n)
    f = np.fft.rfftfreq(n, 1.0 / SR)
    band = np.exp(-0.5 * ((f - fc) / (0.35 * fc)) ** 2)
    body = np.fft.irfft(np.fft.rfft(noise) * band, n)
    body /= max(np.abs(body).max(), 1e-9)
    tt = np.arange(n) / SR
    env = np.minimum(1.0, tt / 0.002) * np.exp(-tt / rng.uniform(0.02, 0.05))
    return body * env * rng.uniform(0.25, 0.7)


out = np.zeros((N, 16))
for _ in range(90):
    t0 = rng.uniform(0.0, SECS - 0.2)
    theta = rng.uniform(0.0, 2 * np.pi)
    phi = np.deg2rad(rng.uniform(-55.0, 70.0))
    fc = rng.uniform(1200.0, 5200.0)
    d = droplet(fc)
    i0 = int(t0 * SR)
    i1 = min(N, i0 + len(d))
    out[i0:i1] += d[: i1 - i0, None] * sh_sn3d(theta, phi)[None, :]

out *= 0.9 / np.abs(out).max()
os.makedirs("/tmp/orain", exist_ok=True)
sf.write("/tmp/orain/rain_TOA.wav", out.astype(np.float32), SR,
         subtype="PCM_24")
print("wrote rain_TOA.wav", out.shape, "peak %.3f" % np.abs(out).max())
