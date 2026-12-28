#!/usr/bin/env python3
"""Synthesizes the FreePats Synth Drums' Crisp Snare (assets/samples/crisp-snare.wav).

The classic analog snare: two short tuned tones for the drum, and bright noise
that outlasts them for the wires. Made from scratch, from nobody's recording.
Needs only Python.

    python3 scripts/make-crisp-snare.py [out.wav]
"""
import math, pathlib, random, sys, wave

RATE, SECONDS = 48000, 0.7
out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(__file__).parent.parent / 'assets/samples/crisp-snare.wav'
rnd = random.Random(909)

def highpass(x, hz, q=0.7):
    w = 2 * math.pi * hz / RATE; a = math.sin(w) / (2 * q); c = math.cos(w)
    b0, b1, a0, a1, a2 = (1 + c) / 2, -(1 + c), 1 + a, -2 * c, 1 - a
    x1 = x2 = y1 = y2 = 0.0; y = []
    for s in x:
        o = (b0 * s + b1 * x1 + b0 * x2 - a1 * y1 - a2 * y2) / a0
        x2, x1, y2, y1 = x1, s, y1, o; y.append(o)
    return y

n = int(RATE * SECONDS)
noise = highpass(highpass([rnd.uniform(-1, 1) for _ in range(n)], 1400), 700)
soft = 0.0; samples = []; p1 = p2 = 0.0
for i in range(n):
    t = i / RATE
    bend = 1 + 0.45 * math.exp(-t / 0.006)
    p1 += 2 * math.pi * 185 * bend / RATE; p2 += 2 * math.pi * 332 * bend / RATE
    start = min(1.0, t / 0.0004)
    drum = 0.62 * math.sin(p1) * math.exp(-t / 0.055) + 0.34 * math.sin(p2) * math.exp(-t / 0.032)
    soft += 0.72 * (noise[i] - soft)                     # takes the glass off the very top
    wires = soft * (0.62 * math.exp(-t / 0.085) + 0.40 * math.exp(-t / 0.012))
    s = math.tanh(1.35 * (drum * start + wires * start))
    fade = min(1.0, (SECONDS - t) / 0.15)
    samples.append(s * fade * fade)

samples = highpass(samples, 90)
peak = max(map(abs, samples))
out.parent.mkdir(parents=True, exist_ok=True)
with wave.open(str(out), 'wb') as w:
    w.setnchannels(1); w.setsampwidth(3); w.setframerate(RATE)
    w.writeframes(b''.join(int(s / peak * 0.98 * (2 ** 23 - 1)).to_bytes(3, 'little', signed=True) for s in samples))
print('Wrote %s: %.1f s' % (out, SECONDS))
