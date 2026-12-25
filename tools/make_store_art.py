#!/usr/bin/env python3
"""Store images for Space Fall.

store/icon.png        128x128 catalogue icon, drawn from the game's own sprites
store/icon-small.png  64x64 indexed PNG kept inside the cartridge's ICON block
store/splash.png      320x200 title screen, rendered by the host tests
assets/screenshots/   every host-test screen as PNG

Run tests/run.sh first: it writes the screens to build/shots/.
"""
import random
import sys
from pathlib import Path

from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parent))
import generate_art as art  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SHOTS = ROOT / 'build' / 'shots'


def to_image(pixels):
    h, w = len(pixels), len(pixels[0])
    im = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    for y, row in enumerate(pixels):
        for x, c in enumerate(row):
            if c is not None:
                im.putpixel((x, y), tuple(c) + (255,))
    return im


def icon():
    size = 128
    im = Image.new('RGBA', (size, size))
    top, bottom = (6, 4, 30), (58, 16, 84)
    for y in range(size):
        t = y / (size - 1)
        c = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,)
        ImageDraw.Draw(im).line([(0, y), (size, y)], fill=c)
    rnd = random.Random(7)
    for _ in range(60):
        x, y = rnd.randrange(size), rnd.randrange(size)
        v = rnd.choice([120, 170, 230, 255])
        im.putpixel((x, y), (v, v, min(255, v + 30), 255))
    planet = to_image(art.planet())
    im.alpha_composite(planet, (66, 4))
    # The snare beam under the warden.
    beam = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(beam)
    for i, y in enumerate(range(58, 104, 4)):
        half = 6 + i * 2.6
        col = [(120, 220, 255, 200), (200, 120, 255, 200), (255, 140, 220, 200)][i % 3]
        d.rectangle([40 - half, y, 40 + half, y + 1], fill=col)
    im.alpha_composite(beam)
    warden = to_image(art.parse(art.WARDEN[0], art.WARDEN_COLORS)).resize((48, 48), Image.NEAREST)
    im.alpha_composite(warden, (16, 14))
    ship = to_image(art.parse(art.PLAYER, art.PLAYER_COLORS)).resize((48, 48), Image.NEAREST)
    im.alpha_composite(ship, (70, 74))
    hornet = to_image(art.parse(art.HORNET[0], art.HORNET_COLORS)).resize((32, 32), Image.NEAREST)
    im.alpha_composite(hornet, (88, 40))
    frame = ImageDraw.Draw(im)
    frame.rectangle([0, 0, size - 1, size - 1], outline=(80, 130, 255, 255), width=3)
    return im.convert('RGB')


def main():
    store = ROOT / 'store'
    ic = icon()
    ic.save(store / 'icon.png', optimize=True)
    ic.resize((64, 64), Image.BOX).quantize(
        128, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE).save(
        store / 'icon-small.png', optimize=True)
    if not (SHOTS / 'title.ppm').exists():
        sys.exit('run tests/run.sh first: build/shots/title.ppm is missing')
    Image.open(SHOTS / 'title.ppm').convert('RGB').save(store / 'splash.png', optimize=True)
    out = ROOT / 'assets' / 'screenshots'
    out.mkdir(parents=True, exist_ok=True)
    for ppm in sorted(SHOTS.glob('*.ppm')):
        Image.open(ppm).convert('RGB').save(out / (ppm.stem + '.png'), optimize=True)
    for name in ('icon.png', 'icon-small.png', 'splash.png'):
        print(f'{name}: {(store / name).stat().st_size} bytes')


if __name__ == '__main__':
    main()
