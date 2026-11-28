#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 the Revolver authors
"""Generates core/evo_tables.h: the constant tables of the Revolver core (an Evolver-style synth).

    python3 tools/gen_evo_tables.py core/evo_tables.h

The generated header is committed, so a build needs no Python. Nothing here is taken from another
synthesizer's data: the 128-wave bank is this project's own (families of additive waves), and every
scale (filter Hz, envelope times, glide) is a design choice, because the Evolver manual does not state them.
"""
import math
import sys

FS = 44100          # sample rate of the FM-1's audio
BLK = 32            # samples per control block
BLK_MS = BLK * 1000.0 / FS


def fmt(vals, per=12):
    out, line = [], []
    for v in vals:
        line.append(str(int(v)))
        if len(line) == per:
            out.append("    " + ", ".join(line) + ",")
            line = []
    if line:
        out.append("    " + ", ".join(line) + ",")
    return "\n".join(out)


def table(ctype, name, vals, per=12, comment=""):
    s = ""
    if comment:
        s += "/* " + comment + " */\n"
    s += "static const %s %s[%d] = {\n%s\n};\n\n" % (ctype, name, len(vals), fmt(vals, per))
    return s


# ---------------------------------------------------------------- sine, Q15, 1024 steps + a guard
sine = [round(32767 * math.sin(2 * math.pi * i / 1024)) for i in range(1025)]

# ---------------------------------------------------------------- pitch: phase increment per 1/16 semitone, octave 0
# MIDI note 0 = 8.1758 Hz. One octave is 192 steps of 1/16 semitone; the table has the guard entry at 192.
pitch = []
for k in range(193):
    f = 8.175798915643707 * 2 ** (k / 192.0)
    pitch.append(round(f / FS * 2 ** 32))

# ---------------------------------------------------------------- filter: g = tan(pi fc / FS), Q20, per 1/8 semitone
# fc = 16744 Hz at the top value (164), falling 12 steps per octave; capped below Nyquist.
FILT_TOP = 164
fg = []
for k in range(FILT_TOP * 8 + 2):
    p = k / 8.0
    fc = min(16744.0 * 2 ** ((p - FILT_TOP) / 12.0), 0.45 * FS)
    fg.append(round(math.tan(math.pi * fc / FS) * (1 << 20)))

# ---------------------------------------------------------------- envelopes: 0..110
# Full-scale time T = 1 ms * 2^(i/8): 1 ms .. 13.8 s. Per control block: the linear step (Q24 of full scale)
# and the exponential coefficient (Q16) that covers 99 % of the distance in T.
env_lin, env_exp = [], []
for i in range(111):
    t_ms = 2 ** (i / 8.0)
    blocks = max(1.0, t_ms / BLK_MS)
    env_lin.append(min(1 << 24, round((1 << 24) / blocks)))
    env_exp.append(min(65535, round(65536 * (1 - math.exp(-4.6 / blocks)))))

# ---------------------------------------------------------------- glide: 1..100 -> step per block, 1/256 semitone
# Time for an octave = 2 ms * 2^(g/10): 2.2 ms .. 2 s.
glide = [0]
for g in range(1, 101):
    t_oct = 2.0 * 2 ** (g / 10.0)
    glide.append(min(65535, round(12 * 256 * BLK_MS / t_oct)))

# ---------------------------------------------------------------- LFO rate 0..150 (unsynced): phase step per block
# f = 0.03 Hz * 2^(p / 11.5): 0.03 Hz .. 245 Hz. 151..160 are tempo-synced (computed in the core).
lfo = []
for i in range(151):
    f = 0.03 * 2 ** (i / 11.5)
    lfo.append(min(2 ** 32 - 1, round(f / (FS / BLK) * 2 ** 32)))

# blocks an envelope-3 delay of the given time index lasts (time index 0..110 as the envelopes)
env_blk = [max(1, round(max(1.0, (2 ** (i / 8.0)) / BLK_MS))) for i in range(111)]

# ---------------------------------------------------------------- feedback delay length for FB Freq 0..48 (C0 .. C4), Q8 samples
fblen = [round(FS / (16.351597831287414 * 2 ** (i / 12.0)) * 256) for i in range(49)]

# ---------------------------------------------------------------- tanh, Q15, x = i/64, i in 0..256
tanh = [round(32767 * math.tanh(i / 64.0)) for i in range(257)]

# ---------------------------------------------------------------- the 128-wave bank (128 samples each, 16 bit)
N = 128
PEAK = 32000


def additive(amps, phases=None):
    """amps: {harmonic: amplitude}, sine terms (cos if a phase is given); Lanczos-smoothed to tame ringing."""
    w = [0.0] * N
    top = max(amps) if amps else 1
    for h, a in amps.items():
        if h >= N // 2:
            continue
        sig = 1.0 if h == 0 else (math.sin(math.pi * h / (top + 1)) / (math.pi * h / (top + 1)))
        ph = phases.get(h, 0.0) if phases else 0.0
        for n in range(N):
            w[n] += a * sig * math.sin(2 * math.pi * h * n / N + ph)
    return w


def norm(w):
    m = max(abs(x) for x in w) or 1.0
    return [round(PEAK * x / m) for x in w]


def saw_amps(maxh=63):
    return {h: 1.0 / h for h in range(1, maxh + 1)}


def square_amps(maxh=63):
    return {h: 1.0 / h for h in range(1, maxh + 1, 2)}


def tri_wave():
    return [2 * abs(2 * (n / N) - 1) - 1 for n in range(N)]


def pulse_amps(duty, maxh=63):
    return {h: math.sin(math.pi * h * duty) / h for h in range(1, maxh + 1)}


def pulse_wave(duty, maxh=63):
    # sin(pi h d) terms are cosine-phased about the pulse centre: build as a difference of two saws
    a = additive({h: 1.0 / h for h in range(1, maxh + 1)})
    sh = int(round(duty * N))
    return [a[n] - a[(n - sh) % N] for n in range(N)]


waves = []
waves.append(norm(additive({1: 1.0})))                                  # 0 sine
waves.append(norm(tri_wave()))                                          # 1 triangle
waves.append(norm(additive(saw_amps())))                                # 2 saw
waves.append(norm(additive(square_amps())))                             # 3 square
waves.append(norm(pulse_wave(0.25)))                                    # 4 pulse 25 %
waves.append(norm(pulse_wave(0.125)))                                   # 5 pulse 12.5 %
waves.append(norm(additive({1: 1.0, 3: 0.33, 5: 0.2, 7: 0.14})))        # 6 soft square
waves.append(norm(additive({h: 1.0 / (h * h) for h in range(1, 40, 2)})))   # 7 triangle-like (odd 1/h^2)
for k in range(2, 18):                                                  # 8..23: sine + k-th harmonic
    waves.append(norm(additive({1: 1.0, k: 0.8})))
for i in range(16):                                                     # 24..39: odd stacks, spectral tilt
    p = 0.4 + i * 0.12
    waves.append(norm(additive({h: 1.0 / (h ** p) for h in range(1, 64, 2)})))
for i in range(16):                                                     # 40..55: formant-like peak at harmonic h0
    h0 = 2 + i
    waves.append(norm(additive({h: math.exp(-((h - h0) ** 2) / 2.0) + 0.15 / h for h in range(1, 40)})))
for i in range(16):                                                     # 56..71: pulse widths 5 % .. 50 %
    waves.append(norm(pulse_wave(0.05 + 0.03 * i)))
for i in range(16):                                                     # 72..87: wavefolded sine, gain 1 .. 16
    g = 1 + i
    waves.append(norm([math.sin(g * math.sin(2 * math.pi * n / N)) for n in range(N)]))
for i in range(7):                                                      # 88..94: phase distortion
    a = 0.15 + 0.1 * i

    def warp(x, a=a):
        x %= 1.0
        return (x / (2 * a)) * 0.5 if x < a else 0.5 + (x - a) / (1 - a) * 0.5
    waves.append(norm([math.sin(2 * math.pi * warp(n / N)) for n in range(N)]))
waves.append([0] * N)                                                   # 95 blank
assert len(waves) == 96, len(waves)
for i in range(32):                                                     # 96..127: user slots, start as copies of 0..31
    waves.append(list(waves[i]))
assert len(waves) == 128

def bandlimit(w, maxh):
    """keep harmonics 0..maxh of a 128-sample wave (a plain DFT cut; user-slot waves get the same treatment)"""
    out = [0.0] * N
    for h in range(0, maxh + 1):
        c = sum(w[n] * math.cos(2 * math.pi * h * n / N) for n in range(N)) * (2.0 / N)
        sn = sum(w[n] * math.sin(2 * math.pi * h * n / N) for n in range(N)) * (2.0 / N)
        if h == 0:
            c *= 0.5
        for n in range(N):
            out[n] += c * math.cos(2 * math.pi * h * n / N) + sn * math.sin(2 * math.pi * h * n / N)
    return [int(max(-32767, min(32767, round(x)))) for x in out]


# band-limited copies for higher notes: harmonics <= 31, 15, 7 (the core picks by the oscillator's pitch)
mips = [[bandlimit(w, mh) for w in waves] for mh in (31, 15, 7)]
flat = [v for w in waves for v in w]

# ---------------------------------------------------------------- write
hdr = """/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the Revolver authors */
/* GENERATED by tools/gen_evo_tables.py: do not edit. Sample rate %d Hz, control block %d samples. */
#pragma once
#include <stdint.h>

#define EVO_TBL_FS %d
#define EVO_TBL_BLK %d
#define EVO_FILT_TOP %d

""" % (FS, BLK, FS, BLK, FILT_TOP)

body = ""
body += table("int16_t", "EVO_SINE", sine, comment="sine, Q15, 1024 steps over a cycle, plus a guard entry")
body += table("uint32_t", "EVO_PITCH", pitch, 6,
              "phase increment (2^32 = one cycle per sample) per 1/16 semitone of octave 0 (MIDI note 0 = 8.18 Hz), "
              "with a guard entry")
body += table("uint32_t", "EVO_FG", fg, 8,
              "filter g = tan(pi fc / fs), Q20, per 1/8 step of the filter value 0..164 (top = 16.7 kHz, 12 steps an octave)")
body += table("uint32_t", "EVO_ENV_LIN", env_lin, 8, "envelope time 0..110: linear step per block, Q24 of full scale")
body += table("uint16_t", "EVO_ENV_EXP", env_exp, 8, "envelope time 0..110: exponential coefficient per block, Q16")
body += table("uint16_t", "EVO_GLIDE", glide, 10, "glide 0..100: step per block in 1/256 semitone (0 = none)")
body += table("uint32_t", "EVO_LFO_INC", lfo, 8, "LFO 0..150: phase step per control block (2^32 = one cycle)")
body += table("uint16_t", "EVO_ENV_BLK", env_blk, 10, "envelope time 0..110 as a number of control blocks")
body += table("uint32_t", "EVO_FBLEN", fblen, 8, "feedback delay length in 1/256 sample for FB Freq 0..48 (C0 = 16.35 Hz up to C4)")
body += table("int16_t", "EVO_TANH", tanh, 10, "tanh(i / 64), Q15, i = 0..256")
body += "/* the 128-wave bank, 128 samples each; 0..94 generated here, 95 blank, 96..127 user slots (copies of 0..31) */\n"
body += "static const int16_t EVO_WAVES[128][128] = {\n"
for w in waves:
    body += "    {" + ", ".join(str(v) for v in w) + "},\n"
body += "};\n"
body += "/* band-limited copies of the bank for high notes: harmonics up to 31, 15 and 7 */\n"
body += "static const int16_t EVO_WAVES_MIP[3][128][128] = {\n"
for m in mips:
    body += "  {\n"
    for w in m:
        body += "    {" + ", ".join(str(v) for v in w) + "},\n"
    body += "  },\n"
body += "};\n"

out = sys.argv[1] if len(sys.argv) > 1 else "core/evo_tables.h"
with open(out, "w") as f:
    f.write(hdr + body)
print("wrote %s (%d bytes)" % (out, len(hdr + body)))
