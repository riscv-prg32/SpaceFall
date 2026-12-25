"""Original boss sprites for Space Fall, drawn from shaded primitives.

Each boss is 48x40 and left-right symmetric, so only the left half (24
columns) is stored; the cartridge mirrors it when the boss arrives. Two frames
animate wings, claws, crystals and engines.
"""
import math

W, H, HALF = 48, 40, 24
BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]


def rgb(text):
    return tuple(int(text[i:i + 2], 16) for i in (1, 3, 5))


def ramp(*colors):
    return [rgb(c) for c in colors]


def pick(colors, value, x, y):
    value = max(0.0, min(0.999, value)) * (len(colors) - 1)
    base = int(value)
    if value - base > (BAYER[y % 4][x % 4] + 0.5) / 16:
        base += 1
    return colors[base]


class Canvas:
    def __init__(self):
        self.px = [[None] * W for _ in range(H)]

    def ellipse(self, cx, cy, rx, ry, colors, stripes=0):
        for y in range(H):
            for x in range(HALF):
                dx, dy = (x + 0.5 - cx) / rx, (y + 0.5 - cy) / ry
                d = dx * dx + dy * dy
                if d <= 1:
                    light = 0.62 * math.sqrt(1 - d) - 0.55 * dy + 0.18
                    if stripes and int(y - cy + 40) % stripes == 0:
                        light -= 0.45
                    self.px[y][x] = pick(colors, light, x, y)

    def poly(self, points, colors, top=1.0, bottom=0.15):
        ys = [p[1] for p in points]
        lo, hi = min(ys), max(ys)
        for y in range(H):
            for x in range(HALF):
                inside, j = False, len(points) - 1
                for i in range(len(points)):
                    (xi, yi), (xj, yj) = points[i], points[j]
                    if (yi > y + 0.5) != (yj > y + 0.5) and \
                            x + 0.5 < (xj - xi) * (y + 0.5 - yi) / (yj - yi) + xi:
                        inside = not inside
                    j = i
                if inside:
                    t = (y - lo) / max(1, hi - lo)
                    self.px[y][x] = pick(colors, top + (bottom - top) * t, x, y)

    def outline(self, color):
        src = [row[:] for row in self.px]
        for y in range(H):
            for x in range(HALF):
                if src[y][x] is None and any(
                        0 <= y + b < H and 0 <= x + a < HALF and src[y + b][x + a] is not None
                        for a, b in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                    self.px[y][x] = color
        return self

    def half(self):
        return [row[:HALF] for row in self.px]


GOLD = ramp('#804010', '#d08010', '#ffd040', '#ffffa0')
EYE = ramp('#a00020', '#ff3030', '#ffb0a0')
DARK = rgb('#200830')


def queen(f):
    c = Canvas()
    violet = ramp('#401060', '#8020a0', '#e050d0', '#ffb0ff')
    wing = ramp('#205080', '#40a0d0', '#a0ffff')
    d = 4 if f else 0
    c.poly([(20, 14), (3, 3 + d), (0, 13 + d), (8, 21), (20, 20)], wing)
    c.poly([(19, 19), (4, 25 + d // 2), (7, 34), (20, 26)], wing)
    c.ellipse(24, 27, 10, 12, violet, 4)
    c.ellipse(24, 14, 8, 7, GOLD)
    c.ellipse(24, 7, 7, 5, violet)
    c.ellipse(19.5, 7, 2.6, 2.6, EYE)
    c.poly([(19, 3), (13 - d // 4, 0), (17, 5)], GOLD)
    c.poly([(20, 36), (24, 40), (24, 34)], GOLD)
    return c.outline(DARK).half()


def claw(f):
    c = Canvas()
    red = ramp('#500810', '#a01818', '#ff4030', '#ffb080')
    steel = ramp('#303050', '#707090', '#c0c0d8', '#ffffff')
    d = 3 if f else 0
    for k in range(3):
        c.poly([(16, 17 + k * 3), (5 - k, 12 + k * 7), (4 - k, 15 + k * 7), (16, 21 + k * 3)], steel)
    c.poly([(12, 13), (4, 20), (8, 24), (15, 18)], red)
    c.ellipse(7, 26, 6.5, 7, red)
    c.poly([(1, 27), (2 - d // 2, 39), (6, 31)], steel)
    c.poly([(8, 31), (12 + d // 2, 39), (13, 27)], steel)
    c.ellipse(24, 15, 15, 11, red)
    c.ellipse(24, 10, 8, 4, GOLD)
    c.ellipse(17, 17, 3, 3, ramp('#ffff80', '#ffffff'))
    c.ellipse(17.5, 18, 1.3, 1.5, [DARK, DARK])
    c.poly([(18, 24), (20, 30 + d // 2), (24, 25)], steel)
    return c.outline(DARK).half()


def eye(f):
    c = Canvas()
    ice = ramp('#103070', '#2080d0', '#70e0ff', '#f0ffff')
    white = ramp('#7080b0', '#c0d0f0', '#ffffff')
    n = 10
    for k in range(n):
        a = (k + (0.5 if f else 0)) * 2 * math.pi / n
        r = 19.5 if (k % 2) == 0 else 16
        tip = (24 + math.cos(a) * (r + 3), 20 + math.sin(a) * r)
        c.poly([tip, (24 + math.cos(a + 0.33) * 11, 20 + math.sin(a + 0.33) * 11),
                (24 + math.cos(a - 0.33) * 11, 20 + math.sin(a - 0.33) * 11)], ice)
    c.ellipse(24, 20, 14, 13, ice)
    c.ellipse(24, 20, 11, 10 if not f else 8.5, white)
    c.ellipse(24, 21, 6.5, 6.5, EYE)
    c.ellipse(24, 21, 2.6, 4.5, [DARK, DARK])
    c.ellipse(21.5, 18.5, 1.4, 1.4, ramp('#ffffff', '#ffffff'))
    return c.outline(DARK).half()


def tyrant(f):
    c = Canvas()
    hull = ramp('#282840', '#606088', '#a8a8d0', '#ffffff')
    green = ramp('#085030', '#10b050', '#80ff90', '#ffffff')
    c.poly([(17, 9), (0, 20), (0, 33), (5, 27), (17, 29)], hull)
    c.poly([(8, 17), (2, 21), (3, 25), (14, 25)], green)
    c.poly([(3, 28), (3, 38), (6, 38), (6, 26)], GOLD)
    c.poly([(12, 27), (12, 36), (15, 36), (15, 27)], GOLD)
    c.poly([(24, 0), (15, 9), (14, 28), (20, 35), (24, 37)], hull)
    c.poly([(20, 3), (12, 0), (15, 8)], GOLD)
    c.ellipse(24, 20, 7, 8, green if not f else green[::-1])
    c.ellipse(24, 20, 3.5, 4.5, EYE)
    c.ellipse(19, 9, 2, 1.6, EYE)
    if f:
        c.poly([(20, 35), (22, 40), (24, 37)], EYE)
    return c.outline(DARK).half()


BOSSES = [('queen', queen), ('claw', claw), ('eye', eye), ('tyrant', tyrant)]
