#!/usr/bin/env python3
"""Synthesize Space Fall's original sound effects.

Every effect is computed from oscillators, noise and envelopes below; nothing
is sampled from a recording. Samples are unsigned 8-bit mono, the format of
PRG32 AUDIO blocks. Low effects use 8000 Hz and bright ones 11025 Hz to keep
the whole set under 36 KB; the cartridge plays each at
pitch = 1024 * rate / 22050 (the engine rate).

Outputs: audio/*.raw, audio/audio.json, src/sfx.h
Run: python3 tools/generate_sfx.py
"""
from __future__ import annotations

import json
import math
import random
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
AUDIO = ROOT / 'audio'


def osc_square(phase, duty=0.5):
    return 1.0 if (phase % 1.0) < duty else -1.0


def osc_tri(phase):
    p = phase % 1.0
    return 4 * p - 1 if p < 0.5 else 3 - 4 * p


def to_u8(samples, gain=1.0):
    peak = max(1e-9, max(abs(s) for s in samples))
    scale = gain * 120 / peak
    return bytes(max(0, min(255, int(round(s * scale)) + 128)) for s in samples)


def env(t, attack, decay_rate):
    a = min(1.0, t / attack) if attack > 0 else 1.0
    return a * math.exp(-t * decay_rate)


def shot(rate):
    n, out, ph = int(0.08 * rate), [], 0.0
    for i in range(n):
        t = i / rate
        f = 600 + 1500 * math.exp(-t * 45)
        ph += f / rate
        out.append(osc_square(ph, 0.3) * env(t, 0.002, 28))
    return out


def hit(rate):
    n, out = int(0.10 * rate), []
    for i in range(n):
        t = i / rate
        mod = math.sin(2 * math.pi * 1230 * t) * 3.0 * math.exp(-t * 20)
        out.append(math.sin(2 * math.pi * 520 * t + mod) * env(t, 0.001, 30))
    return out


def boom(rate, length, seed, drop, decay):
    rng = random.Random(seed)
    n, out, lp, ph = int(length * rate), [], 0.0, 0.0
    for i in range(n):
        t = i / rate
        noise = rng.uniform(-1, 1)
        cutoff = 0.55 * math.exp(-t * 3.2) + 0.04
        lp += (noise - lp) * cutoff
        ph += (drop[0] * math.exp(-t * drop[1]) + 30) / rate
        thump = math.sin(2 * math.pi * ph) * math.exp(-t * 9)
        rumble = 1 + 0.35 * math.sin(2 * math.pi * 11 * t)
        out.append((lp * 1.6 * rumble + thump * 0.7) * env(t, 0.003, decay))
    return out


def dive(rate):
    n, out, ph = int(0.36 * rate), [], 0.0
    for i in range(n):
        t = i / rate
        f = 1450 - 950 * (t / 0.36) + 40 * math.sin(2 * math.pi * 14 * t)
        ph += f / rate
        out.append((math.sin(2 * math.pi * ph) * 0.8 + osc_tri(ph * 2) * 0.2) * env(t, 0.03, 2.0))
    return out


def beam(rate):
    n, out, p1, p2 = int(0.40 * rate), [], 0.0, 0.0
    for i in range(n):
        t = i / rate
        sweep = 0.5 - 0.5 * math.cos(2 * math.pi * t / 0.40)
        f = 320 + 520 * sweep
        p1 += f / rate
        p2 += (f * 1.51) / rate
        trem = 0.7 + 0.3 * math.sin(2 * math.pi * 24 * t)
        out.append((osc_square(p1, 0.5) * 0.5 + math.sin(2 * math.pi * p2) * 0.5) * trem
                   * min(1.0, t / 0.02) * min(1.0, (0.40 - t) / 0.04))
    return out


def capture(rate):
    notes = [880, 830, 784, 740, 698, 659, 622, 587]
    n, out, ph = int(0.40 * rate), [], 0.0
    for i in range(n):
        t = i / rate
        f = notes[min(len(notes) - 1, int(t / 0.05))]
        ph += f / rate
        local = t % 0.05
        out.append(osc_square(ph, 0.25) * env(local, 0.002, 18) * (1 - t / 0.45))
    return out


def chime(rate, notes, step, length, decay=9.0):
    n, out = int(length * rate), []
    for i in range(n):
        t = i / rate
        s = 0.0
        for k, f in enumerate(notes):
            start = k * step
            if t >= start:
                lt = t - start
                s += (math.sin(2 * math.pi * f * lt) + 0.3 * math.sin(2 * math.pi * f * 2.01 * lt)) * env(lt, 0.002, decay)
        out.append(s)
    return out


def blip(rate, freq, length, duty=0.5):
    n, out, ph = int(length * rate), [], 0.0
    for i in range(n):
        t = i / rate
        ph += freq / rate
        out.append(osc_square(ph, duty) * env(t, 0.001, 40))
    return out


def select(rate):
    return [a + b for a, b in zip(blip(rate, 988, 0.12) + [0.0] * 0,
                                  [0.0] * int(0.05 * rate) + blip(rate, 1318, 0.07))]


def efire(rate):
    rng = random.Random(5)
    n, out, ph = int(0.05 * rate), [], 0.0
    for i in range(n):
        t = i / rate
        ph += (1900 - 9000 * t) / rate
        out.append((osc_square(ph, 0.5) * 0.6 + rng.uniform(-0.4, 0.4)) * env(t, 0.001, 50))
    return out


def power(rate):
    """A rising arpeggio with a bright edge: a capsule collected."""
    notes, n, out, ph = [523, 659, 784, 1047, 1319], int(0.24 * rate), [], 0.0
    for i in range(n):
        t = i / rate
        ph += notes[min(4, int(t / 0.045))] / rate
        out.append((osc_square(ph, 0.25) * 0.6 + osc_tri(ph) * 0.4) * env(t % 0.045, 0.002, 12) * (1 - t / 0.26))
    return out


def shield(rate):
    n, out = int(0.18 * rate), []
    for i in range(n):
        t = i / rate
        s = math.sin(2 * math.pi * 340 * t + 4 * math.sin(2 * math.pi * 510 * t) * math.exp(-t * 9))
        out.append(s * env(t, 0.002, 14))
    return out


def alarm(rate):
    """Two-tone klaxon: a boss is coming."""
    n, out, ph = int(0.28 * rate), [], 0.0
    for i in range(n):
        t = i / rate
        ph += (440 if t < 0.14 else 330) / rate
        out.append((osc_square(ph, 0.5) * 0.6 + osc_tri(ph * 2) * 0.4)
                   * min(1.0, (t % 0.14) / 0.008) * min(1.0, (0.14 - t % 0.14) / 0.03))
    return out


def laser(rate):
    rng = random.Random(8)
    n, out, ph = int(0.28 * rate), [], 0.0
    for i in range(n):
        t = i / rate
        ph += (150 + 60 * math.sin(2 * math.pi * 31 * t)) / rate
        out.append((osc_square(ph, 0.4) * 0.6 + rng.uniform(-0.5, 0.5))
                   * min(1.0, t / 0.01) * min(1.0, (0.28 - t) / 0.06))
    return out


EFFECTS = [
    # id name, synth, rate, gain
    ('SHOT', lambda r: shot(r), 11025, 0.80),
    ('HIT', lambda r: hit(r), 11025, 0.85),
    ('BOOM', lambda r: boom(r, 0.32, 1, (260, 12), 9), 8000, 1.0),
    ('PBOOM', lambda r: boom(r, 0.46, 2, (180, 4), 5.5), 8000, 1.0),
    ('DIVE', lambda r: dive(r), 8000, 0.65),
    ('BEAM', lambda r: beam(r), 8000, 0.70),
    ('CAPTURE', lambda r: capture(r), 8000, 0.75),
    ('LIFE', lambda r: chime(r, [1047, 1319, 1568, 2093], 0.06, 0.35), 8000, 0.85),
    ('TICK', lambda r: blip(r, 1760, 0.04, 0.25), 11025, 0.55),
    ('MENU', lambda r: blip(r, 1175, 0.035), 11025, 0.50),
    ('SELECT', lambda r: select(r), 11025, 0.60),
    ('EFIRE', lambda r: efire(r), 11025, 0.45),
    ('OK', lambda r: chime(r, [1319, 1976], 0.08, 0.22, 14), 8000, 0.75),
    ('POWER', lambda r: power(r), 8000, 0.75),
    ('SHIELD', lambda r: shield(r), 8000, 0.80),
    ('ALARM', lambda r: alarm(r), 8000, 0.70),
    ('LASER', lambda r: laser(r), 8000, 0.75),
]


def main():
    AUDIO.mkdir(exist_ok=True)
    samples = []
    header = ['// Generated by tools/generate_sfx.py: sample ids in the AUDIO block and',
              '// the pitch that plays each at its own rate (1024 * rate / 22050).',
              '#pragma once']
    total = 0
    for i, (name, synth, rate, gain) in enumerate(EFFECTS):
        data = to_u8(synth(rate), gain)
        total += len(data)
        fname = f'{name.lower()}.raw'
        (AUDIO / fname).write_bytes(data)
        samples.append({'file': fname, 'base_note': 60, 'loop': False, 'interpolate': True})
        header.append(f'#define SFX_{name} {i}')
        header.append(f'#define SFX_{name}_PITCH {round(1024 * rate / 22050)}')
    config = {'_comment': 'Generated by tools/generate_sfx.py: original synthesized effects, '
                          'unsigned 8-bit mono; music is the MOD module in src/music.c.',
              'samples': samples, 'instruments': [], 'tracks': []}
    (AUDIO / 'audio.json').write_text(json.dumps(config, indent=2) + '\n')
    (ROOT / 'src/sfx.h').write_text('\n'.join(header) + '\n')
    print(f'sfx: {len(EFFECTS)} effects, {total} bytes')


if __name__ == '__main__':
    main()
