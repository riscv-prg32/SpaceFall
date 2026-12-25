#!/usr/bin/env python3
"""Generate every Space Fall graphic: original pixel art, rotations, logo,
planet, explosions, badges and the bold arcade font.

PRG32 draws into an 8-bit indexed framebuffer. An RGB565 colour handed to the
firmware becomes the palette index of the 6x6x6 colour cube *below* it
(`prg32_gfx_cube_index`, which truncates each channel). This generator
therefore snaps every colour of the art to a cube entry and stores, for each
one, the *key* RGB565 value that truncates exactly onto that entry. The art
then looks on the console exactly as in `assets/sprite-sheet.png`.

Outputs:
  src/art.h, src/art.c      sprite data (packed 2/4-bpp indices), palettes,
                            the sine table and the descriptor set-up code
  assets/sprite-sheet.png   a 3x preview of every sheet

Run: python3 tools/generate_art.py
"""
from __future__ import annotations

import colorsys
import math
import random
from pathlib import Path

from PIL import Image

from boss_art import BOSSES
from font7 import GLYPHS, ORDER

ROOT = Path(__file__).resolve().parents[1]

# ------------------------------------------------------------ colour cube ---
R_LEVELS = [(r * 31 // 5) * 255 // 31 for r in range(6)]
G_LEVELS = [(g * 63 // 5) * 255 // 63 for g in range(6)]
B_LEVELS = R_LEVELS


def cube_rgb(r, g, b):
    """Displayed 8-bit RGB of cube entry (r, g, b), levels 0..5."""
    return (R_LEVELS[r], G_LEVELS[g], B_LEVELS[b])


def key565(r, g, b):
    """The RGB565 value the firmware maps onto cube entry (r, g, b)."""
    r5, g6, b5 = (r * 31 + 4) // 5, (g * 63 + 4) // 5, (b * 31 + 4) // 5
    assert r5 * 5 // 31 == r and g6 * 5 // 63 == g and b5 * 5 // 31 == b
    return (r5 << 11) | (g6 << 5) | b5


def nearest_level(value, levels):
    return min(range(6), key=lambda i: abs(levels[i] - value))


def snap(rgb):
    """Nearest cube entry (r, g, b) for an 8-bit colour."""
    return (nearest_level(rgb[0], R_LEVELS), nearest_level(rgb[1], G_LEVELS),
            nearest_level(rgb[2], B_LEVELS))


def hexrgb(text):
    text = text.lstrip('#')
    return tuple(int(text[i:i + 2], 16) for i in (0, 2, 4))


# --------------------------------------------------------------- the art ---
# Every sprite below was drawn for Space Fall. '.' is transparent.
PLAYER = [
    '.......WW.......',
    '.......WW.......',
    '......WBBW......',
    '......WBbW......',
    '.....GWBBWG.....',
    '.....GWWWWG.....',
    '..R..GWWWWG..R..',
    '..R.GWWRRWWG.R..',
    '.RRGWWRWWRWWGRR.',
    'RRWWWWRWWRWWWWRR',
    'RWWGGWWWWWWGGWWR',
    'RW.gGWWWWWWGg.WR',
    'R..gGGWRRWGGg..R',
    '...g..rRRr..g...',
    '......YOOY......',
    '.......YY.......',
]
PLAYER_FLAME = [
    '......OYYO......',
    '.......OO.......',
]
PLAYER_COLORS = {
    'W': '#ffffff', 'G': '#9c9cb0', 'g': '#5a5a78', 'R': '#ff3030',
    'r': '#a01818', 'B': '#3a6cff', 'b': '#a8e0ff', 'Y': '#ffff40',
    'O': '#ff9020',
}
CAPTIVE_COLORS = {
    'W': '#ff7070', 'G': '#c83030', 'g': '#781818', 'R': '#ffffff',
    'r': '#a0a0a0', 'B': '#ffd040', 'b': '#ffff90', 'Y': '#ff9020',
    'O': '#ff3030',
}

MITE = [[
    '................',
    '...Y........Y...',
    '..YY..c..c..YY..',
    '..Yy...cc...yY..',
    '.YYy..CCCC..yYY.',
    '.Yy..CCWWCC..yY.',
    '.Yy.CCCWWCCC.yY.',
    '..yyCCCCCCCCyy..',
    '...yCCRCCRCCy...',
    '....CCCCCCCC....',
    '.....cCCCCc.....',
    '....c.cCCc.c....',
    '...c...cc...c...',
    '..c..........c..',
    '................',
    '................',
], [
    '................',
    '................',
    '......c..c......',
    '.......cc.......',
    '......CCCC......',
    '.....CCWWCC.....',
    '.YY.CCCWWCCC.YY.',
    'YYyyCCCCCCCCyyYY',
    'Yy.yCCRCCRCCy.yY',
    'Y...CCCCCCCC...Y',
    '.....cCCCCc.....',
    '.....c.CC.c.....',
    '....c..cc..c....',
    '....c......c....',
    '................',
    '................',
]]
MITE_COLORS = {'C': '#30c8ff', 'c': '#2040d0', 'Y': '#ffe040', 'y': '#e08020',
               'W': '#ffffff', 'R': '#ff2020'}
MITE_GOLD = {'C': '#ffd030', 'c': '#c06000', 'Y': '#ffffff', 'y': '#a0a0c0',
             'W': '#ffffff', 'R': '#2040ff'}

HORNET = [[
    '................',
    '.W............W.',
    '.WW....RR....WW.',
    '.WWW..RYYR..WWW.',
    '..WWW.RYYR.WWW..',
    '..wWWRRRRRRWWw..',
    '...wWROOOORWw...',
    '....RROWWORR....',
    '...RRROOOORRR...',
    '..RR.RRRRRR.RR..',
    '..R..rRRRRr..R..',
    '.....r.RR.r.....',
    '.......rr.......',
    '................',
    '................',
    '................',
], [
    '................',
    '................',
    '.......RR.......',
    '......RYYR......',
    'WWW...RYYR...WWW',
    '.WWWWRRRRRRWWWW.',
    '..wwWROOOORWww..',
    '....RROWWORR....',
    '...RRROOOORRR...',
    '..RR.RRRRRR.RR..',
    '..R..rRRRRr..R..',
    '.....r.RR.r.....',
    '.......rr.......',
    '................',
    '................',
    '................',
]]
HORNET_COLORS = {'W': '#f0f0ff', 'w': '#8890c0', 'R': '#ff3020', 'r': '#a01010',
                 'Y': '#ffff50', 'O': '#ff9000'}
HORNET_SILVER = {'W': '#60ffb0', 'w': '#209060', 'R': '#c8c8e0', 'r': '#6868a0',
                 'Y': '#ff3030', 'O': '#ffffff'}

WARDEN = [[
    '.....Y.YY.Y.....',
    '.....YYYYYY.....',
    '....GGGGGGGG....',
    '...GgWWGGWWgG...',
    '...GgWRGGRWgG...',
    '..GGGGGGGGGGGG..',
    '.LLGGgGGGGgGGLL.',
    'LLL.GGGGGGGG.LLL',
    'LL..gGLLLLGg..LL',
    'L...ggGLLGgg...L',
    'L....gGGGGg....L',
    '.....g.gg.g.....',
    '....gg....gg....',
    '...gg......gg...',
    '................',
    '................',
], [
    '.....Y.YY.Y.....',
    'L....YYYYYY....L',
    'LL..GGGGGGGG..LL',
    'LLLGgWWGGWWgGLLL',
    '.LLGgWRGGRWgGLL.',
    '..GGGGGGGGGGGG..',
    '...GGgGGGGgGG...',
    '....GGGGGGGG....',
    '....gGLLLLGg....',
    '....ggGLLGgg....',
    '.....gGGGGg.....',
    '.....g.gg.g.....',
    '.....g....g.....',
    '....gg....gg....',
    '................',
    '................',
]]
WARDEN_COLORS = {'G': '#30e050', 'g': '#108030', 'L': '#60e0ff', 'Y': '#ffd020',
                 'W': '#ffffff', 'R': '#ff2020'}
WARDEN_HURT = {'G': '#c050ff', 'g': '#6020a0', 'L': '#ff80c0', 'Y': '#ffd020',
               'W': '#ffffff', 'R': '#ff2020'}
WARDEN_PRISM = {'G': '#ff5030', 'g': '#a02010', 'L': '#ffff60', 'Y': '#60ffff',
                'W': '#ffffff', 'R': '#2040ff'}

SHOT = ['.Y.', 'YWY', 'YWY', '.W.', '.Y.', '.Y.', '.O.', '.O.']
SHOT_COLORS = {'Y': '#ffff60', 'W': '#ffffff', 'O': '#ff8020'}
EBULLET = ['.R.', 'RWR', 'RWR', 'RWR', '.R.', '.r.']
EBULLET_COLORS = {'R': '#ff3060', 'W': '#ffffff', 'r': '#a02040'}

SDCARD = [
    '..#######.',
    '.#########',
    '#LL#L#L###',
    '#LL#L#L###',
    '##########',
    '##########',
    '##########',
    '##########',
    '##########',
    '##########',
    '##########',
    '##########',
]
SD_OK = {'#': '#20c050', 'L': '#ffd040'}
SD_NONE = {'#': '#5a5a6a', 'L': '#9c9cb0'}
SD_BUSY = {'#': '#ffb020', 'L': '#ffffff'}

BADGES = [[
    '.#......',
    '.##.....',
    '.###....',
    '.####...',
    '.###....',
    '.##.....',
    '.#......',
    '.#......',
    '.#......',
    '.#......',
    '.#......',
    '###.....',
], [
    '.RRRR...',
    '.RYYRR..',
    '.RYYYRR.',
    '.RYYRR..',
    '.RRRR...',
    '.#......',
    '.#......',
    '.#......',
    '.#......',
    '.#......',
    '.#......',
    '###.....',
], [
    '..BBBB..',
    '.BWWWWB.',
    'BWWBBWWB',
    'BWBWWBWB',
    'BWWBBWWB',
    '.BWWWWB.',
    '..BBBB..',
    '...##...',
    '...##...',
    '...##...',
    '..####..',
    '.######.',
], [
    '...YY...',
    '..YWWY..',
    '.YWYYWY.',
    'YYYOOYYY',
    '.YYOOYY.',
    '..YYYY..',
    '.YY..YY.',
    'YY....YY',
    '........',
    '...##...',
    '..####..',
    '.######.',
]]
# Power-up capsules: rapid fire, spread shot, shield, bomb.
ITEM_FRAME = [
    '..########..',
    '.#OOOOOOOO#.',
    '#Oooooooooo#',
    '#Ooo....ooo#',
    '#Ooo....ooo#',
    '#Ooo....ooo#',
    '#Ooo....ooo#',
    '#Ooo....ooo#',
    '#Ooo....ooo#',
    '#oooooooooo#',
    '.#oooooooo#.',
    '..########..',
]
ITEM_GLYPHS = [
    ['WWW.', 'W..W', 'WWW.', 'W.W.', 'W..W', '....'],
    ['W..W', 'W..W', '.WW.', '.WW.', '.WW.', '....'],
    ['WWWW', 'W..W', 'W..W', '.WW.', '....', '....'],
    ['..W.', '.W..', 'WWWW', 'WWWW', 'WWWW', '.WW.'],
]
ITEM_TINTS = [('#ff8010', '#c02010'), ('#40c0ff', '#2040d0'), ('#40ff60', '#107030'), ('#ff70ff', '#8020a0')]


def item_frames():
    frames = []
    for glyph, (light, dark) in zip(ITEM_GLYPHS, ITEM_TINTS):
        colors = {'#': '#ffffff', 'O': light, 'o': dark, 'W': '#ffffff'}
        rows = [list(r) for r in ITEM_FRAME]
        for y in range(6):
            for x in range(4):
                rows[3 + y][4 + x] = glyph[y][x] if glyph[y][x] != '.' else 'o'
        frames.append(parse([''.join(r) for r in rows], colors))
    return frames


BADGE_COLORS = {'#': '#c8c8d8', 'R': '#ff3030', 'Y': '#ffd030', 'B': '#3060ff',
                'W': '#ffffff', 'O': '#ff7010'}


def parse(rows, colors):
    width = len(rows[0])
    for row in rows:
        assert len(row) == width, (row, width)
    return [[None if ch == '.' else hexrgb(colors[ch]) for ch in row] for row in rows]


def recolor(rows, colors):
    return parse(rows, colors)


# ---------------------------------------------------------------- sheets ---
class Sheet:
    """Frames of equal size sharing one palette of at most 2**bpp - 1 colours."""

    def __init__(self, name, frames, bpp=4, lead=0, turns=0):
        # lead + turns frames are stored; the rest are quarter turns of them.
        self.lead, self.turns = lead, turns
        self.name = name
        self.frames = frames
        self.h = len(frames[0])
        self.w = len(frames[0][0])
        self.bpp = bpp
        cubes = []
        for frame in frames:
            assert len(frame) == self.h and all(len(r) == self.w for r in frame), name
            for row in frame:
                for px in row:
                    if px is not None:
                        c = snap(px)
                        if c not in cubes:
                            cubes.append(c)
        cubes.sort(key=lambda c: (sum(cube_rgb(*c)), c))
        limit = (1 << bpp) - 1
        assert len(cubes) <= limit, f'{name}: {len(cubes)} colours > {limit}'
        self.cubes = cubes

    def index(self, px):
        return 0 if px is None else 1 + self.cubes.index(snap(px))

    def packed(self):
        out = bytearray()
        for frame in self.frames[:self.lead + self.turns] if self.turns else self.frames:
            bits = []
            for row in frame:
                for px in row:
                    bits.append(self.index(px))
            per_byte = 8 // self.bpp
            while len(bits) % per_byte:
                bits.append(0)
            for i in range(0, len(bits), per_byte):
                value = 0
                for j in range(per_byte):
                    value = (value << self.bpp) | bits[i + j]
                out.append(value)
        return bytes(out)

    def palette_keys(self, remap=None):
        """Key RGB565 values; remap swaps colours (base cube -> new rgb)."""
        keys = [0]
        for c in self.cubes:
            if remap and c in remap:
                keys.append(key565(*snap(remap[c])))
            else:
                keys.append(key565(*c))
        return keys


def swap_map(rows_colors_base, rows_colors_new):
    """Cube remap from one colour letter table to another."""
    mapping = {}
    for letter, base in rows_colors_base.items():
        mapping[snap(hexrgb(base))] = hexrgb(rows_colors_new[letter])
    return mapping


# ---------------------------------------------------- rotation (RotSprite-ish)
def scale2x(img):
    """EPX/Scale2x: doubles a pixel image while keeping diagonal edges smooth."""
    h, w = len(img), len(img[0])
    out = [[None] * (w * 2) for _ in range(h * 2)]
    for y in range(h):
        for x in range(w):
            p = img[y][x]
            a = img[y - 1][x] if y > 0 else p
            b = img[y][x + 1] if x < w - 1 else p
            c = img[y][x - 1] if x > 0 else p
            d = img[y + 1][x] if y < h - 1 else p
            e0 = e1 = e2 = e3 = p
            if c == a and c != d and a != b:
                e0 = a
            if a == b and a != c and b != d:
                e1 = b
            if d == c and d != b and c != a:
                e2 = c
            if b == d and b != a and d != c:
                e3 = d
            out[2 * y][2 * x], out[2 * y][2 * x + 1] = e0, e1
            out[2 * y + 1][2 * x], out[2 * y + 1][2 * x + 1] = e2, e3
    return out


def rotate(img, heading):
    """Rotate a head-up sprite so its head points along heading (0..255)."""
    h, w = len(img), len(img[0])
    big = scale2x(scale2x(scale2x(img)))
    a = heading * 2 * math.pi / 256
    hx, hy = math.sin(a), math.cos(a)
    s, c = hx, -hy
    out = [[None] * w for _ in range(h)]
    cx, cy = w / 2, h / 2
    for y in range(h):
        for x in range(w):
            px, py = x + 0.5 - cx, y + 0.5 - cy
            sx = c * px + s * py + cx
            sy = -s * px + c * py + cy
            bx, by = int(math.floor(sx * 8 + 1e-6)), int(math.floor(sy * 8 + 1e-6))
            if 0 <= bx < w * 8 and 0 <= by < h * 8:
                out[y][x] = big[by][bx]
    return out


def quarter(img):
    """An exact quarter turn counter-clockwise: 64 heading units, 4 headings on."""
    n = len(img)
    return [[img[x][n - 1 - y] for x in range(n)] for y in range(n)]


def directional(frames_up):
    """16 headings x len(frames) frames: frame = dir * n + anim. Headings 4 to
    15 are quarter turns of 0 to 3, which the cartridge repeats at start-up
    (art_expand), so only the first four headings take space in the package."""
    n, result = len(frames_up), []
    for d in range(16):
        for k, frame in enumerate(frames_up):
            if d >= 4:
                result.append(quarter(result[(d - 4) * n + k]))
            else:
                result.append(frame if d == 0 else rotate(frame, 128 + d * 16))
    return result


# ------------------------------------------------------------ explosions ---
def explosion(size, frames, palette, seed, particles):
    rng = random.Random(seed)
    sparks = [(rng.uniform(0, 2 * math.pi), rng.uniform(0.35, 1.0), rng.randint(0, 2))
              for _ in range(particles)]
    result = []
    c = size / 2
    for k in range(frames):
        t = (k + 1) / frames
        img = [[None] * size for _ in range(size)]
        core = (size * 0.30) * (1 - t) ** 0.6 * (1.6 if k == 0 else 1.0)
        for y in range(size):
            for x in range(size):
                d = math.hypot(x + 0.5 - c, y + 0.5 - c)
                if d < core:
                    q = d / max(core, 0.01)
                    level = min(len(palette) - 1, int(q * 3 + k * 1.2))
                    img[y][x] = palette[level]
        ring = (size * 0.48) * t ** 0.7
        for ang, speed, extra in sparks:
            r = ring * speed
            for tail in range(1 + extra):
                rr = r - tail * 1.1
                if rr < 0:
                    continue
                x = int(c + math.cos(ang) * rr)
                y = int(c + math.sin(ang) * rr)
                if 0 <= x < size and 0 <= y < size:
                    level = min(len(palette) - 1, int(tail + k * 0.9 + (1 - speed) * 2))
                    img[y][x] = palette[level]
        result.append(img)
    return result


MITE1 = {'C': '#ff5050', 'c': '#901010', 'Y': '#ffb030', 'y': '#b04010', 'W': '#ffffff', 'R': '#ffff40'}
MITE2 = {'C': '#e0ffff', 'c': '#5080d0', 'Y': '#60c0ff', 'y': '#2050a0', 'W': '#ffffff', 'R': '#ff30c0'}
MITE3 = {'C': '#50ff70', 'c': '#107030', 'Y': '#e060ff', 'y': '#702090', 'W': '#ffffff', 'R': '#ff2020'}
HORNET1 = {'W': '#ffe080', 'w': '#b06020', 'R': '#c040ff', 'r': '#601090', 'Y': '#60ffff', 'O': '#ff90ff'}
HORNET2 = {'W': '#a0e0ff', 'w': '#4070b0', 'R': '#4060ff', 'r': '#2020a0', 'Y': '#ffffff', 'O': '#80c0ff'}
HORNET3 = {'W': '#ffb0ff', 'w': '#904090', 'R': '#20c080', 'r': '#106040', 'Y': '#ffff50', 'O': '#a0ff60'}
LIVERIES = [('mite1', 'mite', MITE_COLORS, MITE1), ('mite2', 'mite', MITE_COLORS, MITE2),
            ('mite3', 'mite', MITE_COLORS, MITE3), ('hornet1', 'hornet', HORNET_COLORS, HORNET1),
            ('hornet2', 'hornet', HORNET_COLORS, HORNET2), ('hornet3', 'hornet', HORNET_COLORS, HORNET3)]
NEBULA_TONES = [('#200060', '#400090', '#6020c0'), ('#600020', '#902010', '#c04020'),
                ('#003070', '#0060a0', '#2090c0'), ('#004030', '#107050', '#30a060')]


def sheet_by(sheets, name):
    return next(s for s in sheets if s.name == name)


def hue(rgb, shift):
    h, l, s = colorsys.rgb_to_hls(*(v / 255 for v in rgb))
    return tuple(int(v * 255) for v in colorsys.hls_to_rgb((h + shift) % 1, l, s))


BOOM_PAL = [hexrgb(h) for h in ('#ffffff', '#ffff80', '#ffd030', '#ff8010', '#ff3010',
                                 '#a01010', '#602060')]
BIG_PAL = [hexrgb(h) for h in ('#ffffff', '#c0f0ff', '#ffff80', '#ffb030', '#ff5010',
                                '#c02020', '#802060', '#402080')]


# ------------------------------------------------------------------ logo ---
LOGO_GRADIENT = [hexrgb(h) for h in ('#ffff90', '#ffe040', '#ffb020', '#ff8010',
                                      '#ff4020', '#e02050', '#b01080')]


def logo():
    text = 'SPACE FALL'
    scale, gap = 4, 3
    glyph_w = 7 * scale
    height = 7 * scale
    shear = 8
    width = sum((16 if ch == ' ' else glyph_w + gap) for ch in text) + shear + 4
    mask = [[0] * width for _ in range(height)]
    x0 = 2
    for ch in text:
        if ch == ' ':
            x0 += 16
            continue
        rows = GLYPHS[ch]
        for gy in range(7):
            for gx in range(7):
                if rows[gy][gx] == '#':
                    for sy in range(scale):
                        for sx in range(scale):
                            y = gy * scale + sy
                            x = x0 + gx * scale + sx + (height - 1 - y) * shear // height
                            mask[y][x] = 1
        x0 += glyph_w + gap
    H, W = height + 4, width + 3
    img = [[None] * W for _ in range(H)]
    on = lambda x, y: 0 <= y < height and 0 <= x < width and mask[y][x]
    shadow, outline = hexrgb('#200840'), hexrgb('#400060')
    for y in range(H):
        for x in range(W):
            if on(x - 3, y - 3):
                img[y][x] = shadow
    for y in range(height):
        for x in range(width):
            if not on(x, y) and any(on(x + dx, y + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)):
                img[y + 1][x + 1] = outline
    for y in range(height):
        band = LOGO_GRADIENT[min(len(LOGO_GRADIENT) - 1, y * len(LOGO_GRADIENT) // height)]
        for x in range(width):
            if on(x, y):
                color = band
                if not on(x, y - 1) or not on(x - 1, y):
                    color = hexrgb('#ffffff')
                elif not on(x, y + 1) or not on(x + 1, y):
                    color = hexrgb('#801060')
                if (y % scale == 1) and on(x, y) and (x + y) % 9 == 0:
                    color = hexrgb('#ffffff')
                img[y + 1][x + 1] = color
    return img


# ---------------------------------------------------------------- planet ---
BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]
PLANET_RAMP = [hexrgb(h) for h in ('#200830', '#401060', '#602080', '#a03080',
                                    '#d05090', '#f090a0', '#ffd0b0')]
BAND_RAMP = [hexrgb(h) for h in ('#301020', '#602010', '#a04010', '#e07020', '#ffb040')]
RING_RAMP = [hexrgb(h) for h in ('#105060', '#2090a0', '#40d0e0', '#c0ffff')]


def dither(ramp, value, x, y):
    value = max(0.0, min(1.0, value)) * (len(ramp) - 1)
    base = int(value)
    frac = value - base
    if base < len(ramp) - 1 and frac * 16 > BAYER[y % 4][x % 4] + 0.5:
        base += 1
    return ramp[base]


def planet():
    W, H = 72, 48
    cx, cy, rad = 36, 24, 18.5
    rx, ry = 34.0, 9.0
    tilt = -0.18
    img = [[None] * W for _ in range(H)]
    lx, ly, lz = -0.55, -0.55, 0.63

    def ring_at(x, y):
        dx, dy = x + 0.5 - cx, y + 0.5 - cy
        u = dx * math.cos(tilt) + dy * math.sin(tilt)
        v = -dx * math.sin(tilt) + dy * math.cos(tilt)
        q = (u / rx) ** 2 + (v / ry) ** 2
        if 0.62 < q < 1.0 and not 0.78 < q < 0.82:
            return (q - 0.62) / 0.38, v
        return None

    for y in range(H):
        for x in range(W):
            ring = ring_at(x, y)
            if ring and ring[1] < 0:
                img[y][x] = dither(RING_RAMP, 1.0 - ring[0] * 0.8, x, y)
            dx, dy = (x + 0.5 - cx) / rad, (y + 0.5 - cy) / rad
            d2 = dx * dx + dy * dy
            if d2 <= 1.0:
                dz = math.sqrt(1 - d2)
                light = max(0.0, dx * lx + dy * ly + dz * lz) * 0.9 + 0.08
                band = math.sin((dy * 1.1 + 0.08 * math.sin(dx * 5)) * 9.0)
                if band > 0.45:
                    img[y][x] = dither(BAND_RAMP, light * 0.95, x, y)
                else:
                    img[y][x] = dither(PLANET_RAMP, light, x, y)
            if ring and ring[1] >= 0:
                shade = 1.0 - ring[0] * 0.8
                if d2 <= 1.15 and ring[1] < 3:
                    shade *= 0.8
                img[y][x] = dither(RING_RAMP, shade, x, y)
    return img


def meteor():
    """A cratered rock lit from the top left; quarter turns make it tumble."""
    rock = [hexrgb(h) for h in ('#301808', '#603018', '#a06030', '#e0a060', '#ffe0b0')]
    img = [[None] * 16 for _ in range(16)]
    for y in range(16):
        for x in range(16):
            dx, dy = x + 0.5 - 8, y + 0.5 - 8
            a = math.atan2(dy, dx)
            r = 6.7 + 0.8 * math.sin(3 * a + 1) + 0.5 * math.sin(5 * a)
            d = math.hypot(dx, dy)
            if d <= r:
                light = 0.62 - (dx + dy) * 0.055
                for cx, cy, cr in ((-2, -1.5, 2.2), (2.5, 2.5, 1.8), (2, -3.5, 1.2)):
                    q = math.hypot(dx - cx, dy - cy)
                    if q < cr:
                        light -= 0.35
                    elif q < cr + 0.8:
                        light += 0.15
                img[y][x] = dither(rock, light, x, y)
    return img


def nebula():
    """A soft dithered cloud: three tones, recoloured for each sector."""
    rng = random.Random(21)
    blobs = [(rng.uniform(14, 50), rng.uniform(12, 32), rng.uniform(5, 10)) for _ in range(9)]
    tones = [(6, 6, 6), (58, 58, 58), (107, 107, 107)]
    img = [[None] * 64 for _ in range(44)]
    for y in range(44):
        for x in range(64):
            v = sum(math.exp(-((x - a) ** 2 / 2.2 + (y - b) ** 2) / (r * r)) for a, b, r in blobs)
            v = v * 0.8 + 0.12 * math.sin(x * 0.45 + y * 0.3) - 0.35
            k = int(v * 1.6 + (BAYER[y % 4][x % 4] + 0.5) / 16)
            if k > 0:
                img[y][x] = tones[min(3, k) - 1]
    return img


def shield():
    img = [[None] * 24 for _ in range(24)]
    for y in range(24):
        for x in range(24):
            d = math.hypot(x + 0.5 - 12, y + 0.5 - 12)
            if 10.6 < d < 11.9:
                img[y][x] = hexrgb('#ffffff') if y < 8 else hexrgb('#40d0ff')
            elif 9.6 < d <= 10.6 and (x + y) % 2 == 0:
                img[y][x] = hexrgb('#2060e0')
    return img


# ------------------------------------------------------------------ font ---
def font_frames():
    """8x8 frames, 2 bpp: 1 = top tone, 2 = middle, 3 = bottom tone."""
    frames = []
    tones = [None, hexrgb('#000001'), hexrgb('#000002'), hexrgb('#000003')]
    for ch in ORDER:
        rows = GLYPHS[ch]
        img = [[None] * 8 for _ in range(8)]
        for y in range(7):
            tone = 1 if y < 2 else (2 if y < 5 else 3)
            for x in range(7):
                if rows[y][x] == '#':
                    img[y][x] = tone
        frames.append(img)
    return frames


FONT_SCHEMES = {
    'WHITE': ('#ffffff', '#d0d0e8', '#9090b8'),
    'YELLOW': ('#ffffa0', '#ffe030', '#ff9010'),
    'RED': ('#ffb0a0', '#ff4030', '#c01030'),
    'CYAN': ('#c0ffff', '#40d0ff', '#2070e0'),
    'GREEN': ('#c0ffc0', '#40ff60', '#10a040'),
    'ORANGE': ('#ffe080', '#ffa020', '#e05010'),
    'PURPLE': ('#ffc0ff', '#e070ff', '#9030e0'),
    'GRAY': ('#a0a0b0', '#787890', '#505068'),
    'SHADOW': ('#000020', '#000020', '#000020'),
}


def font_bytes(frames):
    out = bytearray()
    for img in frames:
        bits = [0 if px is None else px for row in img for px in row]
        for i in range(0, 64, 4):
            out.append((bits[i] << 6) | (bits[i + 1] << 4) | (bits[i + 2] << 2) | bits[i + 3])
    return bytes(out)


# --------------------------------------------------------------- emitting ---
def c_bytes(name, data):
    lines = [f'static const uint8_t {name}[{len(data)}] = {{']
    for i in range(0, len(data), 24):
        lines.append('  ' + ','.join(f'0x{b:02x}' for b in data[i:i + 24]) + ',')
    lines.append('};')
    return '\n'.join(lines)


def c_u16(name, values):
    return (f'static const uint16_t {name}[{len(values)}] = {{'
            + ','.join(f'0x{v:04x}' for v in values) + '};')


EXPAND_C = """
/* 4-bpp 16x16 sheets keep a quarter of their headings: copy the stored frames
 * and derive each later one as a quarter turn of the frame `turns` before it. */
static void art_expand(uint8_t *dst, const uint8_t *src, int lead, int turns, int frames) {
  int i, f, x, y;
  for (i = 0; i < (lead + turns) * 128; i++) dst[i] = src[i];
  for (f = lead + turns; f < frames; f++) {
    const uint8_t *from = dst + (f - turns) * 128;
    uint8_t *to = dst + f * 128;
    for (y = 0; y < 16; y++) {
      for (x = 0; x < 16; x++) {
        int sx = 15 - y;
        uint8_t b = from[x * 8 + (sx >> 1)], v = (uint8_t)((sx & 1) ? (b & 15) : (b >> 4));
        if (x & 1) to[y * 8 + (x >> 1)] |= v;
        else to[y * 8 + (x >> 1)] = (uint8_t)(v << 4);
      }
    }
  }
}
/* Mirror a stored left half (24x40, 4 bpp) into a 48x40 frame. */
static void art_mirror(uint8_t *dst, const uint8_t *src) {
  int x, y;
  for (y = 0; y < 40; y++, dst += 24, src += 12)
    for (x = 0; x < 12; x++) {
      dst[x] = src[x];
      dst[23 - x] = (uint8_t)((src[x] << 4) | (src[x] >> 4));
    }
}
"""


def main():
    player_frames = [parse(PLAYER, PLAYER_COLORS),
                     parse(PLAYER[:14] + PLAYER_FLAME, PLAYER_COLORS)]
    player_spin = directional([player_frames[0]])
    player = Sheet('player', player_frames + player_spin, lead=2, turns=4)

    mite = Sheet('mite', directional([parse(f, MITE_COLORS) for f in MITE]), turns=8)
    hornet = Sheet('hornet', directional([parse(f, HORNET_COLORS) for f in HORNET]), turns=8)
    warden = Sheet('warden', directional([parse(f, WARDEN_COLORS) for f in WARDEN]), turns=8)
    boom = Sheet('boom', explosion(16, 5, BOOM_PAL, 7, 22))
    bigboom = Sheet('bigboom', explosion(32, 6, BIG_PAL, 11, 46))
    shot = Sheet('shot', [parse(SHOT, SHOT_COLORS)])
    ebullet = Sheet('ebullet', [parse(EBULLET, EBULLET_COLORS)])
    sdcard = Sheet('sdcard', [parse(SDCARD, SD_OK)])
    badges = Sheet('badge', [parse(b, BADGE_COLORS) for b in BADGES])
    logo_sheet = Sheet('logo', [logo()])
    planet_sheet = Sheet('planet', [planet()])
    rock = [meteor()]
    for _ in range(3):
        rock.append(quarter(rock[-1]))
    meteor_sheet = Sheet('meteor', rock, turns=1)
    items = Sheet('item', item_frames())
    nebula_sheet = Sheet('nebula', [nebula()], bpp=2)
    shield_sheet = Sheet('shield', [shield()], bpp=2)
    bosses = [Sheet(name, [draw(0), draw(1)]) for name, draw in BOSSES]
    sheets = [player, mite, hornet, warden, boom, bigboom, shot, ebullet, sdcard,
              badges, logo_sheet, planet_sheet, meteor_sheet, items, nebula_sheet, shield_sheet] + bosses

    # Descriptors: (C id, sheet, palette name).
    palettes = {}
    for s in sheets:
        palettes[s.name] = s.palette_keys()
    palettes['captive'] = player.palette_keys(swap_map(PLAYER_COLORS, CAPTIVE_COLORS))
    palettes['mite_gold'] = mite.palette_keys(swap_map(MITE_COLORS, MITE_GOLD))
    palettes['hornet_silver'] = hornet.palette_keys(swap_map(HORNET_COLORS, HORNET_SILVER))
    palettes['warden_hurt'] = warden.palette_keys(swap_map(WARDEN_COLORS, WARDEN_HURT))
    palettes['warden_prism'] = warden.palette_keys(swap_map(WARDEN_COLORS, WARDEN_PRISM))
    palettes['sd_none'] = sdcard.palette_keys(swap_map(SD_OK, SD_NONE))
    palettes['sd_busy'] = sdcard.palette_keys(swap_map(SD_OK, SD_BUSY))
    # Sector liveries: the same sheets under other palettes.
    ally = dict(PLAYER_COLORS, R='#30c0ff', r='#1060a0', W='#d0ffff', B='#ffd040', b='#ffffa0')
    palettes['ally'] = player.palette_keys(swap_map(PLAYER_COLORS, ally))
    for name, sheet, base, new in LIVERIES:
        palettes[name] = sheet_by(sheets, sheet).palette_keys(swap_map(base, new))
    for k, shift in ((1, 0.12), (2, 0.72), (3, 0.42)):
        palettes[f'planet{k}'] = planet_sheet.palette_keys({c: hue(cube_rgb(*c), shift) for c in planet_sheet.cubes})
    for k, tones in enumerate(NEBULA_TONES):
        palettes[f'nebula{k}'] = [0] + [key565(*snap(hexrgb(t))) for t in tones]
    for scheme, tones in FONT_SCHEMES.items():
        palettes['font_' + scheme.lower()] = [0] + [key565(*snap(hexrgb(t))) for t in tones]

    descriptors = [
        ('PLAYER', player, 'player'), ('CAPTIVE', player, 'captive'),
        ('MITE', mite, 'mite'), ('MITE_GOLD', mite, 'mite_gold'),
        ('HORNET', hornet, 'hornet'), ('HORNET_SILVER', hornet, 'hornet_silver'),
        ('WARDEN', warden, 'warden'), ('WARDEN_HURT', warden, 'warden_hurt'),
        ('WARDEN_PRISM', warden, 'warden_prism'),
        ('BOOM', boom, 'boom'), ('BIGBOOM', bigboom, 'bigboom'),
        ('SHOT', shot, 'shot'), ('EBULLET', ebullet, 'ebullet'),
        ('SD_OK', sdcard, 'sdcard'), ('SD_NONE', sdcard, 'sd_none'), ('SD_BUSY', sdcard, 'sd_busy'),
        ('BADGE', badges, 'badge'), ('LOGO', logo_sheet, 'logo'), ('PLANET', planet_sheet, 'planet'),
        ('PLANET1', planet_sheet, 'planet1'), ('PLANET2', planet_sheet, 'planet2'), ('PLANET3', planet_sheet, 'planet3'),
        ('NEBULA', nebula_sheet, 'nebula0'), ('NEBULA1', nebula_sheet, 'nebula1'),
        ('NEBULA2', nebula_sheet, 'nebula2'), ('NEBULA3', nebula_sheet, 'nebula3'),
        ('ALLY', player, 'ally'), ('METEOR', meteor_sheet, 'meteor'), ('ITEM', items, 'item'),
        ('SHIELD', shield_sheet, 'shield'),
        ('MITE1', mite, 'mite1'), ('MITE2', mite, 'mite2'), ('MITE3', mite, 'mite3'),
        ('HORNET1', hornet, 'hornet1'), ('HORNET2', hornet, 'hornet2'), ('HORNET3', hornet, 'hornet3'),
        ('BOSS', bosses[0], 'queen'), ('BOSS1', bosses[1], 'claw'),
        ('BOSS2', bosses[2], 'eye'), ('BOSS3', bosses[3], 'tyrant'),
    ]
    font_ids = [('FONT_' + scheme, 'font_' + scheme.lower()) for scheme in FONT_SCHEMES]
    font_data = font_bytes(font_frames())

    header = ['// Generated by tools/generate_art.py: do not edit by hand.',
              '// Original Space Fall pixel art; see tools/generate_art.py for the sources.',
              '#pragma once', '#include <stdint.h>', '']
    for i, (cid, sheet, _) in enumerate(descriptors):
        header.append(f'#define SPR_{cid} {i}')
    for j, (cid, _) in enumerate(font_ids):
        header.append(f'#define SPR_{cid} {len(descriptors) + j}')
    header.append(f'#define SPR_COUNT {len(descriptors) + len(font_ids)}')
    for sheet in sheets:
        up = sheet.name.upper()
        header.append(f'#define ART_{up}_W {sheet.w}')
        header.append(f'#define ART_{up}_H {sheet.h}')
        header.append(f'#define ART_{up}_FRAMES {len(sheet.frames)}')
    header.append(f'#define ART_FONT_GLYPHS {len(ORDER)}')
    header.append('')

    body = ['// Generated by tools/generate_art.py: do not edit by hand.',
            '// Packed palette indices (MSB first), key RGB565 palettes and set-up code.', '']
    total = 0
    for sheet in sheets:
        data = sheet.packed()
        total += len(data)
        body.append(c_bytes(f'art_px_{sheet.name}', data))
    body.append(c_bytes('art_px_font', font_data))
    total += len(font_data)
    for name, keys in palettes.items():
        body.append(c_u16(f'art_pal_{name}', keys))
    sine = [int(round(math.sin(i * 2 * math.pi / 256) * 4096)) for i in range(256)]
    body.append('// sin(i * 2pi / 256) in Q12; cos(a) = art_sin[(a + 64) & 255].')
    body.append('static const int16_t art_sin[256] = {' + ','.join(map(str, sine)) + '};')
    fmap = [255] * 96
    for i, ch in enumerate(ORDER):
        fmap[ord(ch) - 32] = i
    for ch in 'abcdefghijklmnopqrstuvwxyz':
        fmap[ord(ch) - 32] = ORDER.index(ch.upper())
    body.append('// ASCII 32..127 -> font frame (255 = not drawn).')
    body.append('static const uint8_t art_font_map[96] = {' + ','.join(map(str, fmap)) + '};')
    body.append('')
    body.append('// Descriptors are filled at run time: a static initializer holding')
    body.append('// pointers would need relocations, which portable cartridges lack.')
    body.append('static prg32_indexed_sprite_t art_spr[SPR_COUNT];')
    body.append('static void art_set(int id, const uint8_t *px, const uint16_t *pal, uint16_t pc,')
    body.append('                    uint16_t w, uint16_t h, uint16_t frames, uint8_t bpp) {')
    body.append('  art_spr[id].pixels = px; art_spr[id].palette = pal; art_spr[id].palette_count = pc;')
    body.append('  art_spr[id].width = w; art_spr[id].height = h; art_spr[id].frame_count = frames;')
    body.append('  art_spr[id].bits_per_pixel = bpp; art_spr[id].transparent_index = 0;')
    body.append('}')
    for sheet in sheets:
        if sheet.turns:
            body.append(f'static uint8_t art_ram_{sheet.name}[{len(sheet.frames) * sheet.w * sheet.h // 2}];')
    body.append(EXPAND_C)
    body.append('static void art_init(void) {')
    for sheet in sheets:
        if sheet.turns:
            body.append(f'  art_expand(art_ram_{sheet.name}, art_px_{sheet.name}, {sheet.lead}, {sheet.turns}, '
                        f'{len(sheet.frames)});')
    for cid, sheet, pal in descriptors:
        body.append(f'  art_set(SPR_{cid}, art_{"ram" if sheet.turns else "px"}_{sheet.name}, art_pal_{pal}, {len(palettes[pal])}, '
                    f'{sheet.w}, {sheet.h}, {len(sheet.frames)}, {sheet.bpp});')
    for cid, pal in font_ids:
        body.append(f'  art_set(SPR_{cid}, art_px_font, art_pal_{pal}, 4, 8, 8, {len(ORDER)}, 2);')
    body.append('}')
    body.append('')

    (ROOT / 'src/art.h').write_text('\n'.join(header) + '\n')
    (ROOT / 'src/art.c').write_text('\n'.join(body) + '\n')

    # Preview sheet, 3x.
    previews = []
    for cid, sheet, pal in descriptors:
        remap = {}
        keys = palettes[pal]
        previews.append((cid, sheet, keys))
    cols = 16
    scale = 3
    rows_img = []
    for cid, sheet, keys in previews:
        n = len(sheet.frames)
        per = max(1, min(cols, 304 // sheet.w))
        lines = (n + per - 1) // per
        im = Image.new('RGB', (per * (sheet.w + 2), lines * (sheet.h + 2)), (8, 8, 24))
        for f, frame in enumerate(sheet.frames):
            ox, oy = (f % per) * (sheet.w + 2), (f // per) * (sheet.h + 2)
            for y, row in enumerate(frame):
                for x, px in enumerate(row):
                    if px is not None:
                        k = keys[sheet.index(px)]
                        r5, g6, b5 = k >> 11, (k >> 5) & 63, k & 31
                        im.putpixel((ox + x, oy + y), cube_rgb(r5 * 5 // 31, g6 * 5 // 63, b5 * 5 // 31))
        rows_img.append(im)
    W = max(im.width for im in rows_img)
    H = sum(im.height + 4 for im in rows_img)
    sheet_img = Image.new('RGB', (W, H), (8, 8, 24))
    y = 0
    for im in rows_img:
        sheet_img.paste(im, (0, y))
        y += im.height + 4
    sheet_img = sheet_img.resize((W * scale, H * scale), Image.Resampling.NEAREST)
    sheet_img.save(ROOT / 'assets/sprite-sheet.png')
    print(f'art: {len(sheets)} sheets, {total} bytes of pixels, {len(palettes)} palettes')


if __name__ == '__main__':
    main()
