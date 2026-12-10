#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
"""Synthesize the opening of the Blue Danube waltz (Strauss II, public
domain) as a test WAV, the way IBM's drivers play a snippet at boot.
Usage: danube.py OUT.WAV"""
import math, struct, sys, wave

RATE, BEAT = 22050, 0.36
N = {"r": 0}
for name, semi in [("C#", 1), ("D", 2), ("E", 4), ("F#", 6), ("G", 7), ("A", 9), ("B", 11)]:
    for octv in range(3, 7):
        N["%s%d" % (name, octv)] = 440.0 * 2 ** ((semi - 9) / 12 + octv - 4)

def phrase(low, high, s1, s2):
    l1, l2, l3 = low
    return [(l1, 1), (l1, 1), (l2, 1), (l3, 1), (high, 3),
            ("r", 1), (s1, 1), (s1, 1), ("r", 1), (s2, 1), (s2, 1)]

tune = (phrase(("D4", "F#4", "A4"), "A4", "A5", "F#5") +
        phrase(("D4", "F#4", "A4"), "A4", "A5", "G5") +
        phrase(("C#4", "E4", "B4"), "B4", "B5", "G5") +
        phrase(("C#4", "E4", "B4"), "B4", "B5", "F#5") +
        phrase(("D4", "F#4", "A4"), "D5", "D6", "A5") +
        phrase(("D4", "F#4", "A4"), "D5", "D6", "B5") +
        [("E4", 1), ("E4", 1), ("G4", 1), ("B4", 1), ("B4", 2), ("G#4", 1),
         ("A4", 1), ("F#5", 2), ("D5", 1), ("D5", 1), ("C#5", 1), ("E5", 1),
         ("D5", 3), ("D4", 3)])
N.update({"G4": 392.0, "G#4": 415.3})

out = []
for note, beats in tune:
    n = int(RATE * BEAT * beats)
    f = N[note]
    for i in range(n):
        t = i / RATE
        env = min(1.0, t / 0.015) * (0.6 + 0.4 * math.exp(-3 * t)) * min(1.0, (n - i) / (RATE * 0.03))
        v = 0.0
        if f:
            v = (math.sin(2 * math.pi * f * t) + 0.45 * math.sin(4 * math.pi * f * t)
                 + 0.2 * math.sin(6 * math.pi * f * t))
        out.append(env * v)
peak = max(abs(s) for s in out) or 1
out = [int(30000 * s / peak) for s in out]
w = wave.open(sys.argv[1], "wb")
w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE)
w.writeframes(b"".join(struct.pack("<h", max(-32767, min(32767, s))) for s in out))
w.close()
print("%s: %.1f s" % (sys.argv[1], len(out) / RATE))
