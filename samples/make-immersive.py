"""Generate a 7.1.4 WAV that pans a source around the listener.

Channel order matches iamf-tools' 7dot1dot4 template:
  0 L7 1 R7 2 C 3 LFE 4 LSS7 5 RSS7 6 LRS7 7 RRS7 8 LTF4 9 RTF4 10 LTB4 11 RTB4
"""
import numpy as np
import soundfile as sf

SR = 48000
SECS = 8.0
N = int(SR * SECS)
t = np.arange(N) / SR

# Horizontal speakers, degrees counter-clockwise from front.
HORIZ = {0: 30, 1: -30, 2: 0, 4: 90, 5: -90, 6: 135, 7: -135}
# Height speakers: front pair and back pair.
HEIGHT = {8: 30, 9: -30, 10: 135, 11: -135}

out = np.zeros((N, 12), dtype=np.float32)

# --- horizontal source: one full revolution, 440 Hz ---
theta = 2 * np.pi * t / SECS
src = np.sin(2 * np.pi * 440 * t) * 0.5
for ch, deg in HORIZ.items():
    phi = np.deg2rad(deg)
    gain = np.clip(np.cos(theta - phi), 0, None) ** 2
    out[:, ch] += src * gain

# --- height source: alternates front/back every 2 s, 880 Hz ---
hi = np.sin(2 * np.pi * 880 * t) * 0.35
front = (np.floor(t / 2) % 2 == 0)
for ch, deg in HEIGHT.items():
    is_front = deg in (30, -30)
    gate = front if is_front else ~front
    phi = np.deg2rad(deg)
    gain = np.clip(np.cos(theta - phi), 0, None) ** 2
    out[:, ch] += hi * gain * gate

# --- LFE: low rumble so the sub is audible ---
out[:, 3] = (np.sin(2 * np.pi * 55 * t) * 0.25).astype(np.float32)

peak = np.abs(out).max()
out *= 0.9 / peak
sf.write("/tmp/immersive/immersive.wav", out, SR, subtype="PCM_24")
print("wrote /tmp/immersive/immersive.wav", out.shape, "peak", float(np.abs(out).max()))
