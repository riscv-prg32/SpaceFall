#!/usr/bin/env python3
"""Compose Space Fall's original soundtrack as one 4-channel ProTracker module.

Every melody, chord progression, drum groove and waveform here was written for
Space Fall. Nothing is transcribed from any game, film or recording.

The module holds eleven songs that share patterns and instruments. The cartridge
picks a song by rewriting the order list (module bytes 950..1079) between
prg32_audio_mod_stop() and prg32_audio_mod_play(). Unused order entries keep
naming the highest pattern so the pattern count, and so every sample offset,
never changes.

Channels: 0 lead, 1 arpeggio/pad, 2 bass, 3 drums. Each pattern starts with
gentle 8xx panning (lead a little left, arpeggio a little right, bass and drums
centred), so the music is stereo on two speakers and loses nothing in mono.

Outputs:
  src/music.h, src/music.c      C data for the cartridge
  build/spacefall.mod           the module, playable in any MOD player
  build/music-preview.wav       an offline mono render (--wav)

Run: python3 tools/compose_music.py [--wav]
"""
from __future__ import annotations

import argparse
import math
import random
import struct
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

PERIODS = [856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453,
           428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,
           214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113]
NOTE = {'C': 0, 'C#': 1, 'Db': 1, 'D': 2, 'D#': 3, 'Eb': 3, 'E': 4, 'F': 5,
        'F#': 6, 'Gb': 6, 'G': 7, 'G#': 8, 'Ab': 8, 'A': 9, 'A#': 10, 'Bb': 10, 'B': 11}


def midi(name):
    return 12 * (int(name[-1]) + 1) + NOTE[name[:-1]]


# ------------------------------------------------------------ instruments ---
def clip8(v):
    return max(-127, min(127, int(round(v))))


def harmonic_cycle(length, harmonics):
    raw = [sum(a * math.sin(2 * math.pi * h * i / length) for h, a in harmonics) for i in range(length)]
    peak = max(abs(v) for v in raw)
    return [clip8(v / peak * 118) for v in raw]


def pulse_cycle(length, duty, level=100):
    high = int(length * duty)
    return [level if i < high else -level for i in range(length)]


def kick():
    out, phase = [], 0.0
    for i in range(1300):
        t = i / 8287
        freq = 45 + 140 * math.exp(-t * 28)
        phase += 2 * math.pi * freq / 8287
        out.append(clip8(127 * math.sin(phase) * math.exp(-t * 11)))
    return out


def snare():
    rng = random.Random(3)
    out, lp = [], 0.0
    for i in range(1500):
        t = i / 8287
        noise = rng.uniform(-1, 1)
        lp += (noise - lp) * 0.6
        tone = math.sin(2 * math.pi * 185 * t) * math.exp(-t * 30)
        out.append(clip8((lp * 0.9 * math.exp(-t * 14) + tone * 0.6) * 120))
    return out


def hat():
    rng = random.Random(9)
    out, prev = [], 0.0
    for i in range(380):
        t = i / 8287
        noise = rng.uniform(-1, 1)
        hp = noise - prev
        prev = noise
        out.append(clip8(hp * 70 * math.exp(-t * 70)))
    return out


# (name, data, volume, loop, base MIDI of PT C-1)
INSTRUMENTS = [
    ('lead pulse', pulse_cycle(16, 0.25, 96), 44, True, 60),
    ('arp square', [clip8(v * 0.8) for v in pulse_cycle(32, 0.5, 100)], 30, True, 48),
    ('bass', harmonic_cycle(64, [(h, 1 / h) for h in range(1, 9)]), 52, True, 36),
    ('kick', kick(), 64, False, 48),
    ('snare', snare(), 50, False, 48),
    ('hat', hat(), 34, False, 48),
    ('pad organ', harmonic_cycle(64, [(1, 1), (2, 0.5), (3, 0.35), (4, 0.2), (6, 0.1)]), 34, True, 36),
    ('bell', harmonic_cycle(32, [(1, 1), (2, 0.15), (3, 0.3), (5, 0.08)]), 40, True, 48),
]
LEAD, ARP, BASS, KICK, SNARE, HAT, PAD, BELL = range(1, 9)
# Drum samples are recorded at 8287 Hz, the rate of ProTracker C-2 (MIDI C4 here).
DRUMS = {'K': (KICK, 'C4', 64), 'S': (SNARE, 'C4', 50), 'H': (HAT, 'C4', 30),
         'h': (HAT, 'C4', 18)}
DEFAULT_VOL = {LEAD: 40, ARP: 22, BASS: 46, PAD: 28, BELL: 40}


# ---------------------------------------------------------------- notation ---
class Cell:
    __slots__ = ('inst', 'note', 'effect', 'param')

    def __init__(self):
        self.inst, self.note, self.effect, self.param = 0, None, 0, 0


def seq(text, inst, vol=None):
    """'D5:4~ r:2 A4:2!30 S:2' -> list of rows (Cell). ~ vibrato, > fade."""
    rows = []
    for token in text.replace('|', ' ').split():
        body, length = token.rsplit(':', 1)
        tail = ''
        while length and length[-1] in '~>':
            tail += length[-1]
            length = length[:-1]
        length = int(length)
        volume = None
        if '!' in body:
            body, v = body.split('!')
            volume = int(v)
        first = Cell()
        if body in DRUMS:
            first.inst, note, dv = DRUMS[body]
            first.note = midi(note)
            first.effect, first.param = 0xC, volume if volume is not None else dv
        elif body != 'r':
            first.inst = inst
            first.note = midi(body)
            first.effect, first.param = 0xC, volume if volume is not None else (vol or DEFAULT_VOL[inst])
        rows.append(first)
        for k in range(1, length):
            cell = Cell()
            if '~' in tail and k >= 2:
                cell.effect, cell.param = 0x4, 0x34
            if '>' in tail:
                cell.effect, cell.param = 0xA, 0x02
            rows.append(cell)
    return rows


def bass_bars(roots, vol=None, style='drive'):
    parts = []
    for root in roots:
        low = midi(root + '2')
        while low < 36:
            low += 12
        while low > 47:
            low -= 12
        lo, hi = note_name(low), note_name(low + 12)
        if style == 'drive':
            parts.append(f'{lo}:2 {lo}:2 {hi}:2 {lo}:2 {lo}:2 {hi}:2 {lo}:2 {hi}:2')
        elif style == 'half':
            parts.append(f'{lo}:8 {hi}:4 {lo}:4')
        else:
            parts.append(f'{lo}:16')
    return seq(' '.join(parts), BASS, vol)


NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B']


def note_name(m):
    return f'{NAMES[m % 12]}{m // 12 - 1}'


CHORDS = {
    'Dm': ['D4', 'F4', 'A4', 'D5'], 'Bb': ['Bb3', 'D4', 'F4', 'Bb4'],
    'C': ['C4', 'E4', 'G4', 'C5'], 'A': ['A3', 'C#4', 'E4', 'A4'],
    'F': ['F3', 'A3', 'C4', 'F4'], 'Gm': ['G3', 'Bb3', 'D4', 'G4'],
    'D': ['D4', 'F#4', 'A4', 'D5'], 'G': ['G3', 'B3', 'D4', 'G4'],
    'Am': ['A3', 'C4', 'E4', 'A4'],
}
ARP_SHAPE = [0, 1, 2, 3, 2, 1, 2, 3, 0, 1, 2, 3, 2, 1, 3, 2]


def arp_bars(chords, step=1, vol=None, inst=ARP):
    tokens = []
    for chord in chords:
        tones = CHORDS[chord]
        for i in range(0, 16, step):
            tokens.append(f'{tones[ARP_SHAPE[i // step % 16]]}:{step}')
    return seq(' '.join(tokens), inst, vol)


def pad_bars(chords, vol=None):
    return seq(' '.join(f'{CHORDS[c][0]}:8~ {CHORDS[c][2]}:8~' for c in chords), PAD, vol)


def drums(text):
    return seq(text, 0)


class Pattern:
    def __init__(self, name, speed, lead, arp, bass, drum, end=64):
        self.name, self.speed, self.end = name, speed, end
        self.channels = [lead, arp, bass, drum]
        for c, rows in enumerate(self.channels):
            assert len(rows) == end, f'{name} channel {c}: {len(rows)} rows, expected {end}'
            while len(rows) < 64:
                rows.append(Cell())
        # Row 0: speed on the drum channel, gentle panning elsewhere.
        self.put(3, 0, 0xF, speed)
        for c, pan in ((0, 0x68), (1, 0x98), (2, 0x80)):
            self.put(c, 0, 0x8, pan)
        if end < 64:
            for c in (2, 1, 0, 3):
                if self.channels[c][end - 1].effect in (0, 0x4, 0xA):
                    self.channels[c][end - 1].effect, self.channels[c][end - 1].param = 0xD, 0
                    break
            else:
                raise ValueError(f'{name}: no free effect slot for the pattern break')

    def put(self, c, row, effect, param):
        cell = self.channels[c][row]
        if cell.effect in (0, 0x4, 0xA):
            cell.effect, cell.param = effect, param


def compose():
    pats = []

    def add(p):
        pats.append(p)
        return len(pats) - 1

    title_drums = 'K:2 H:2 S:2 H:2 K:2 K:2 S:2 H:1 H:1 ' * 3
    fill = 'K:2 S:1 S:1 K:2 S:1 S:1 S:1 S:1 S:1 S:1 S:2 S:2'
    T1 = add(Pattern('title A', 5,
                     seq('D5:4~ A4:2 D5:2 F5:4~ E5:2 D5:2 | D5:4~ C5:2 Bb4:2 C5:2 D5:2 F5:4~ |'
                         ' E5:4~ G5:4 E5:2 C5:2 D5:2 E5:2 | C#5:6~ E5:2 A5:8~', LEAD),
                     arp_bars(['Dm', 'Bb', 'C', 'A']), bass_bars(['D', 'A#', 'C', 'A']),
                     drums(title_drums + 'K:2 H:2 S:2 H:2 K:2 K:2 S:2 H:1 H:1')))
    T2 = add(Pattern('title B', 5,
                     seq('A5:4~ F5:2 D5:2 A5:4~ G5:2 F5:2 | F5:4~ D5:2 Bb4:2 D5:2 F5:2 Bb5:4~ |'
                         ' A5:4~ G5:2 F5:2 C5:4 F5:2 A5:2 | G5:4~ E5:2 C5:2 E5:8~', LEAD),
                     arp_bars(['Dm', 'Bb', 'F', 'C']), bass_bars(['D', 'A#', 'F', 'C']),
                     drums(title_drums + 'K:2 H:2 S:2 H:2 K:2 K:2 S:2 H:1 H:1')))
    T3 = add(Pattern('title C', 5,
                     seq('G5:6~ F5:2 D5:4 Bb4:4 | A4:4 C#5:4 E5:4 G5:4 | F5:6~ E5:2 D5:4 A4:4 |'
                         ' E5:8~ C#5:4 A4:4', LEAD),
                     arp_bars(['Gm', 'A', 'Dm', 'A']), bass_bars(['G', 'A', 'D', 'A']),
                     drums(title_drums + fill)))
    S1 = add(Pattern('start fanfare', 4,
                     seq('D5:2 F#5:2 A5:2 D6:6~ B5:2 A5:2 | G5:2 B5:2 D6:2 E6:6~ C#6:2 A5:2 | D6:12~ r:4',
                         LEAD, 48),
                     arp_bars(['D', 'G', 'D'], 1, 26), bass_bars(['D', 'G', 'D'], 52, 'half'),
                     drums('K:4 S:2 S:2 K:4 S:2 S:2 K:4 S:2 S:2 K:4 S:1 S:1 S:1 S:1 '
                           'K:2 S:1 S:1 S:1 S:1 S:1 S:1 K:8'), end=48))
    play_drums = 'K:4 h:2 h:2 S:4 h:2 h:2 ' * 3 + 'K:4 h:2 h:2 S:2 S:2 S:2 h:2'
    P1 = add(Pattern('battle A', 6,
                     seq('r:8 A4:4 D5:4 | F5:8~ E5:4 D5:4 | r:8 Bb4:4 D5:4 | E5:12~ r:4', BELL, 30),
                     arp_bars(['Dm', 'Dm', 'Bb', 'C'], 2, 14), bass_bars(['D', 'D', 'A#', 'C'], 40),
                     drums(play_drums)))
    P2 = add(Pattern('battle B', 6,
                     seq('r:8 A4:4 D5:4 | A5:8~ G5:4 F5:4 | G5:8~ Bb5:4 G5:4 | E5:8~ C#5:4 A4:4', BELL, 30),
                     arp_bars(['Dm', 'Dm', 'Gm', 'A'], 2, 14), bass_bars(['D', 'D', 'G', 'A'], 40),
                     drums(play_drums)))
    bonus_drums = 'K:2 H:2 S:2 H:2 ' * 7 + 'K:2 S:2 S:1 S:1 S:1 S:1'
    B1 = add(Pattern('bonus A', 4,
                     seq('F5:2 A5:2 C6:2 A5:2 F5:4 G5:2 A5:2 | G5:2 E5:2 C5:2 E5:2 G5:4 r:4 |'
                         ' A5:2 F5:2 D5:2 F5:2 A5:4 C6:2 D6:2 | Bb5:6~ A5:2 G5:4 F5:4', LEAD, 40),
                     arp_bars(['F', 'C', 'Dm', 'Bb'], 1, 20), bass_bars(['F', 'C', 'D', 'A#'], 46),
                     drums(bonus_drums)))
    B2 = add(Pattern('bonus B', 4,
                     seq('C6:4 A5:2 F5:2 C6:4 D6:2 C6:2 | Bb5:2 A5:2 G5:2 E5:2 C5:4 E5:2 G5:2 |'
                         ' F5:4 D5:2 F5:2 Bb5:4 A5:2 G5:2 | A5:2 G5:2 F5:2 E5:2 G5:8~', LEAD, 40),
                     arp_bars(['F', 'C', 'Bb', 'C'], 1, 20), bass_bars(['F', 'C', 'A#', 'C'], 46),
                     drums(bonus_drums)))
    C1 = add(Pattern('captured', 6,
                     seq('A5:4 G#5:4 G5:4 F#5:4 | F5:6~ E5:2 D5:8~', BELL, 44),
                     seq('D4:16~ C#4:16~', PAD, 26), seq('D3:8 C#3:8 C3:8 A2:8', BASS, 44),
                     drums('K:8 r:8 K:8 S:4 S:4'), end=32))
    R1 = add(Pattern('rescued', 4,
                     seq('D5:2 F#5:2 A5:2 D6:2 F#6:2 A6:6~ | G6:2 F#6:2 E6:2 D6:10~', LEAD, 44),
                     arp_bars(['D', 'G'], 1, 22), seq('D3:4 D3:4 A2:4 D3:4 G2:4 A2:4 D3:8', BASS, 46),
                     drums('K:4 S:4 K:4 S:4 K:2 S:2 S:2 S:2 K:8'), end=32))
    E1 = add(Pattern('stage clear', 5,
                     seq('A5:2 F5:2 D5:2 F5:2 A5:2 D6:6~ | C6:2 A5:2 F5:2 C6:2 D6:8~', LEAD, 42),
                     arp_bars(['Dm', 'F'], 1, 22), seq('D3:4 D3:4 D3:4 D3:4 F2:4 C3:4 D3:8', BASS, 46),
                     drums('K:2 H:2 S:2 H:2 K:2 H:2 S:2 H:2 K:2 S:1 S:1 S:2 S:2 K:8'), end=32))
    G1 = add(Pattern('game over', 8,
                     seq('D5:6~ C5:2 Bb4:4 A4:4 | G4:6~ A4:2 Bb4:4 A4:4 | F4:4 E4:4 D4:8~', BELL, 42),
                     seq('F4:16~ D4:16~ A3:16~', PAD, 22), seq('D3:8 A#2:8 G2:8 A2:8 D2:16', BASS, 40),
                     drums('K:16 K:16 K:8 r:8'), end=48))
    hs_drums = 'K:4 h:4 S:4 h:4 ' * 4
    H1 = add(Pattern('hall of fame A', 5,
                     seq('A5:4~ G5:2 F5:2 C5:4 F5:4 | E5:4~ D5:2 C5:2 E5:4 A5:4 |'
                         ' D5:4~ F5:2 Bb5:2 A5:4 G5:4 | G5:8~ E5:4 C5:4', BELL, 36),
                     arp_bars(['F', 'Am', 'Bb', 'C'], 2, 16), bass_bars(['F', 'A', 'A#', 'C'], 40, 'half'),
                     drums(hs_drums)))
    H2 = add(Pattern('hall of fame B', 5,
                     seq('A5:4 Bb5:4 A5:2 G5:2 F5:4 | F5:4 A5:2 D5:2 F5:8~ |'
                         ' D5:2 F5:2 Bb5:4 A5:2 G5:2 F5:4 | E5:4 G5:4 F5:8~', BELL, 36),
                     arp_bars(['F', 'Dm', 'Bb', 'C'], 2, 16), bass_bars(['F', 'D', 'A#', 'C'], 40, 'half'),
                     drums(hs_drums)))
    # Later sectors: a syncopated lead over the driving bass.
    deep_drums = 'K:2 h:2 S:2 K:2 h:2 K:2 S:2 h:2 ' * 3 + 'K:2 h:2 S:2 K:2 S:2 S:2 S:1 S:1 S:1 S:1'
    P3 = add(Pattern('deep battle A', 5,
                     seq('D5:3 r:1 D5:2 F5:2 A5:6~ G5:2 | F5:3 r:1 F5:2 A5:2 C6:6~ A5:2 |'
                         ' Bb5:3 r:1 A5:2 G5:2 F5:4 D5:4 | E5:6~ G5:2 C#5:8~', LEAD, 30),
                     arp_bars(['Dm', 'F', 'Bb', 'A'], 2, 15), bass_bars(['D', 'F', 'A#', 'A'], 42),
                     drums(deep_drums)))
    P4 = add(Pattern('deep battle B', 5,
                     seq('A5:4~ D6:4 C6:2 A5:2 G5:4 | Bb5:4~ G5:4 A5:2 Bb5:2 D6:4 |'
                         ' C6:4~ A5:4 F5:2 G5:2 A5:4 | G5:6~ E5:2 A5:4 C#5:4', LEAD, 30),
                     arp_bars(['Dm', 'Gm', 'F', 'A'], 2, 15), bass_bars(['D', 'G', 'F', 'A'], 42),
                     drums(deep_drums)))
    # Bosses: a chromatic ostinato that climbs, then an answering lead.
    boss_drums = 'K:2 K:2 S:2 h:2 K:2 K:2 S:2 S:2 ' * 3 + 'K:1 K:1 K:2 S:2 S:2 S:1 S:1 S:1 S:1 S:1 S:1 S:2'
    X1 = add(Pattern('boss A', 4,
                     seq('D5:2 D#5:2 D5:2 r:2 A4:4 G#4:4 | D5:2 D#5:2 D5:2 r:2 Bb4:4 A4:4 |'
                         ' F5:2 F#5:2 F5:2 r:2 D5:4 C#5:4 | G#5:4~ G5:4~ F5:2 E5:2 D#5:2 C#5:2', LEAD, 40),
                     arp_bars(['Dm', 'Dm', 'Bb', 'A'], 1, 17), bass_bars(['D', 'D#', 'D', 'C#'], 52),
                     drums(boss_drums)))
    X2 = add(Pattern('boss B', 4,
                     seq('A5:8~ G#5:4 A5:4 | Bb5:8~ A5:4 G5:4 | F5:4 A5:4 D6:8~ | C#6:6~ Bb5:2 A5:2 G5:2 E5:2 C#5:2',
                         LEAD, 40),
                     arp_bars(['Dm', 'Gm', 'Dm', 'A'], 1, 17), bass_bars(['D', 'G', 'D', 'A'], 52),
                     drums(boss_drums)))
    songs = [
        ('TITLE', [T1, T2, T1, T3], True),
        ('START', [S1], False),
        ('BATTLE', [P1, P2], True),
        ('BONUS', [B1, B2], True),
        ('CAPTURED', [C1], False),
        ('RESCUED', [R1], False),
        ('CLEAR', [E1], False),
        ('GAME_OVER', [G1], False),
        ('HALL', [H1, H2], True),
        ('DEEP', [P3, P4], True),
        ('BOSS', [X1, X1, X2, X2], True),
    ]
    return pats, songs


# ---------------------------------------------------------------- writing ---
def period_for(inst, note):
    base = INSTRUMENTS[inst - 1][4]
    index = note - base
    if not 0 <= index < 36:
        raise ValueError(f'instrument {INSTRUMENTS[inst - 1][0]}: note {note_name(note)} out of range')
    return PERIODS[index]


def build_module(pats, songs):
    out = bytearray(b'Space Fall OST'.ljust(20, b'\0'))
    sample_data = []
    for i in range(31):
        if i < len(INSTRUMENTS):
            name, data, vol, loop, _ = INSTRUMENTS[i]
            if len(data) % 2:
                data = data + [0]
            words = len(data) // 2
            finetune = 1 if loop else 0
            out += name.encode().ljust(22, b'\0')
            out += struct.pack('>HBBHH', words, finetune, vol, 0 if loop else 0, words if loop else 1)
            sample_data.append(bytes(v & 0xFF for v in data))
        else:
            out += bytes(22) + struct.pack('>HBBHH', 0, 0, 0, 0, 1)
    pad = len(pats) - 1
    out += bytes([len(songs[0][1]), 0])
    orders = songs[0][1] + [pad] * (128 - len(songs[0][1]))
    out += bytes(orders)
    out += b'M.K.'
    assert len(out) == 1084
    for p in pats:
        for row in range(64):
            for c in range(4):
                cell = p.channels[c][row]
                period = period_for(cell.inst, cell.note) if cell.note is not None else 0
                inst = cell.inst if cell.note is not None else 0
                out += bytes([(inst & 0xF0) | (period >> 8), period & 0xFF,
                              ((inst & 0x0F) << 4) | cell.effect, cell.param & 0xFF])
    for data in sample_data:
        out += data
    return bytes(out)


def render(module_bytes, pats, songs, path):
    """A simple offline mono render for listening checks (not the engine)."""
    rate = 22050
    out = []
    smp = []
    for name, data, vol, loop, base in INSTRUMENTS:
        smp.append((data, vol, loop))
    for _, order, _ in songs:
        ch = [{'inst': 0, 'pos': 0.0, 'step': 0.0, 'vol': 0, 'period': 0} for _ in range(4)]
        speed = 6
        for pi in order:
            p = pats[pi]
            for row in range(p.end):
                for c in range(4):
                    cell = p.channels[c][row]
                    if cell.effect == 0xF and cell.param < 32:
                        speed = cell.param
                    if cell.note is not None:
                        period = period_for(cell.inst, cell.note)
                        ch[c].update(inst=cell.inst, pos=0.0, period=period,
                                     step=3546895 / period / rate, vol=smp[cell.inst - 1][1])
                    if cell.effect == 0xC:
                        ch[c]['vol'] = cell.param
                for _ in range(speed * rate // 50):
                    s = 0.0
                    for c in range(4):
                        if not ch[c]['inst']:
                            continue
                        data, _, loop = smp[ch[c]['inst'] - 1]
                        i = int(ch[c]['pos'])
                        if i >= len(data):
                            if not loop:
                                continue
                            ch[c]['pos'] %= len(data)
                            i = int(ch[c]['pos'])
                        s += data[i] * ch[c]['vol'] / 64
                        ch[c]['pos'] += ch[c]['step']
                    out.append(max(-32767, min(32767, int(s * 64))))
        out.extend([0] * (rate // 2))
    with wave.open(str(path), 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(struct.pack(f'<{len(out)}h', *out))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--wav', action='store_true')
    args = parser.parse_args()
    pats, songs = compose()
    mod = build_module(pats, songs)
    (ROOT / 'build').mkdir(exist_ok=True)
    (ROOT / 'build/spacefall.mod').write_bytes(mod)
    max_orders = max(len(o) for _, o, _ in songs)
    pad = len(pats) - 1
    header = ['// Generated by tools/compose_music.py: original Space Fall soundtrack.',
              '#pragma once', '#include <stdint.h>',
              f'#define MUSIC_SIZE {len(mod)}u',
              f'#define MUSIC_SONGS {len(songs)}',
              f'#define MUSIC_MAX_ORDERS {max_orders}',
              f'#define MUSIC_PAD_PATTERN {pad}']
    for i, (name, _, _) in enumerate(songs):
        header.append(f'#define SONG_{name} {i}')
    (ROOT / 'src/music.h').write_text('\n'.join(header) + '\n')
    body = ['// Generated by tools/compose_music.py: the module bytes are mutable because',
            '// the cartridge rewrites the order list (bytes 950..1079) to choose a song.',
            f'static uint8_t music_mod[{len(mod)}] = {{']
    for i in range(0, len(mod), 32):
        body.append('  ' + ','.join(str(b) for b in mod[i:i + 32]) + ',')
    body.append('};')
    rows = []
    for _, order, _ in songs:
        rows.append('{' + ','.join(str(v) for v in order + [pad] * (max_orders - len(order))) + '}')
    body.append(f'static const uint8_t music_orders[{len(songs)}][{max_orders}] = {{' + ','.join(rows) + '};')
    body.append(f'static const uint8_t music_lengths[{len(songs)}] = {{' +
                ','.join(str(len(o)) for _, o, _ in songs) + '};')
    body.append(f'static const uint8_t music_loops[{len(songs)}] = {{' +
                ','.join('1' if loop else '0' for _, _, loop in songs) + '};')
    (ROOT / 'src/music.c').write_text('\n'.join(body) + '\n')
    if args.wav:
        render(mod, pats, songs, ROOT / 'build/music-preview.wav')
    print(f'music: {len(pats)} patterns, {len(songs)} songs, {len(mod)} bytes')


if __name__ == '__main__':
    main()
