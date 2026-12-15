"""Generate a third-order Ambisonics WAV: one chime source in 3D.

Third order (16 channels) sharpens localisation compared with the 1OA
sample. Coefficients are real SN3D spherical harmonics in ACN order.

ACN order: (l,m) = (0,0), (1,-1..1), (2,-2..2), (3,-3..3).
"""
import numpy as np
import soundfile as sf

SR = 48000
SECS = 12.0
N = int(SR * SECS)
t = np.arange(N) / SR


def sh_sn3d(theta, phi):
    """Real SN3D spherical harmonics up to order 3, ACN order, shape (N, 16)."""
    st, ct = np.sin(theta), np.cos(theta)
    sp, cp = np.sin(phi), np.cos(phi)
    s2t, c2t = np.sin(2 * theta), np.cos(2 * theta)
    s3t = np.sin(3 * theta)
    s2p = 2 * sp * cp

    y00 = np.ones_like(theta)

    y1m1, y10, y11 = st * cp, sp, ct * cp

    r3_2 = np.sqrt(3.0) / 2.0
    y2m2 = r3_2 * s2t * cp ** 2
    y2m1 = np.sqrt(3.0) * sp * cp * st
    y20 = (3 * sp ** 2 - 1) / 2.0
    y21 = np.sqrt(3.0) * sp * cp * ct
    y22 = r3_2 * c2t * cp ** 2

    r5_8 = np.sqrt(5.0 / 8.0)
    r15_2 = np.sqrt(15.0) / 2.0
    f31 = 3.0 / (2.0 * np.sqrt(6.0)) * (5 * sp ** 2 - 1) * cp
    y3m3 = r5_8 * cp ** 3 * s3t
    y3m2 = r15_2 * sp * cp ** 2 * s2t
    y3m1 = f31 * st
    y30 = (5 * sp ** 3 - 3 * sp) / 2.0
    y31 = f31 * ct
    y32 = r15_2 * sp * cp ** 2 * c2t
    y33 = r5_8 * cp ** 3 * np.cos(3 * theta)

    return np.stack([
        y00,
        y1m1, y10, y11,
        y2m2, y2m1, y20, y21, y22,
        y3m3, y3m2, y3m1, y30, y31, y32, y33,
    ], axis=1)


def chimes():
    """A descending chime figure."""
    out = np.zeros(N)
    notes = [1046.50, 783.99, 659.25, 523.25, 440.00, 392.00]
    for k in range(int(SECS / 0.6)):
        t0 = k * 0.6
        i0, i1 = int(t0 * SR), int(min(SECS, t0 + 1.2) * SR)
        tt = t[i0:i1] - t0
        env = np.minimum(1.0, tt / 0.005) * np.exp(-tt * 2.5)
        out[i0:i1] += np.sin(2 * np.pi * notes[k % len(notes)] * tt) * env * 0.5
    return out


def main():
    src = chimes()
    theta = 2 * np.pi * t / 6.0                    # one lap per 6 s
    phi = np.deg2rad(35.0) * np.sin(2 * np.pi * t / 12.0)  # rises and falls
    out = sh_sn3d(theta, phi) * src[:, None]
    out *= 0.9 / np.abs(out).max()
    sf.write("/tmp/o3oa/chime_TOA.wav", out.astype(np.float32), SR,
             subtype="PCM_24")
    print("wrote chime_TOA.wav", out.shape, "peak %.3f" % np.abs(out).max())


if __name__ == "__main__":
    main()
