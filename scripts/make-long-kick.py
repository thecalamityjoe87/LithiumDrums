#!/usr/bin/env python3
"""Synthesizes the FreePats Synth Drums' Long Kick (assets/samples/long-kick.wav).

The library's own kicks last a quarter of a second. This one is the other
classic analog kind: a sine that drops fast onto a low note and rings there for
about two seconds. Made from scratch, from nobody's recording. Needs only Python.

    python3 scripts/make-long-kick.py [out.wav]
"""
import math, pathlib, random, sys, wave

RATE, SECONDS = 48000, 2.4
NOTE = 49.0          # Hz: G1, so Tune is in semitones from a G
out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(__file__).parent.parent / 'assets/samples/long-kick.wav'
rnd = random.Random(808)
samples, phase, low = [], 0.0, 0.0

for i in range(int(RATE * SECONDS)):
    t = i / RATE
    # The pitch: a very quick drop for the knock, a slower one for the thump,
    # and a last couple of Hz over the ring.
    f = NOTE * (1 + 0.035 * math.exp(-t / 0.35)) + 58 * math.exp(-t / 0.022) + 210 * math.exp(-t / 0.0035)
    phase += 2 * math.pi * f / RATE
    level = 0.80 * math.exp(-t / 0.42) + 0.20 * math.exp(-t / 0.045)
    body = math.sin(phase) * level * min(1.0, t / 0.0006)
    # Gently overdriven, a little lopsided: the harmonics small speakers need.
    body = (math.tanh(1.5 * body + 0.12) - math.tanh(0.12)) / math.tanh(1.5)
    low += 0.35 * (rnd.uniform(-1, 1) - low)             # the click of the trigger, softened
    click = 0.30 * low * math.exp(-t / 0.0018)
    fade = min(1.0, (SECONDS - t) / 0.35)
    samples.append((body + click) * fade * fade * (3 - 2 * fade))

mean = 0.0                                               # the lopsided drive leaves a slow offset: take it out
for i, s in enumerate(samples):
    mean += (s - mean) * (2 * math.pi * 12 / RATE)
    samples[i] = s - mean

peak = max(map(abs, samples))
out.parent.mkdir(parents=True, exist_ok=True)
with wave.open(str(out), 'wb') as w:
    w.setnchannels(1); w.setsampwidth(3); w.setframerate(RATE)
    w.writeframes(b''.join(int(s / peak * 0.98 * (2 ** 23 - 1)).to_bytes(3, 'little', signed=True) for s in samples))
print('Wrote %s: %.1f s' % (out, SECONDS))
