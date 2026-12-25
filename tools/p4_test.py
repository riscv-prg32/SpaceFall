#!/usr/bin/env python3
"""Test the cartridge on a real board over HTTP (made for the ESP32-P4).

    python3 tools/p4_test.py --url http://<board> --slot cart9

Uploads build/spacefall-esp32c6.prg32 to an EMPTY slot (or one that already
holds Space Fall), runs it, plays a short game with remote keys, opens the
network lobby, then leaves the console alone while the attract mode tours the
four sectors and their bosses. Samples /api/runtime all along. Passes when the
board never restarts, the game holds its frame rate, the audio never runs dry
and the free heap is stable. Screenshots go to --out. Selects --restore, the
slot to run afterwards, at the end.
"""
from __future__ import annotations

import argparse
import json
import sys
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--url', required=True)
    ap.add_argument('--slot', required=True)
    ap.add_argument('--restore', help='slot to select at the end')
    ap.add_argument('--cart', type=Path, default=ROOT / 'build/spacefall-esp32c6.prg32')
    ap.add_argument('--out', type=Path, default=ROOT / 'build/p4')
    ap.add_argument('--tour', type=float, default=106, help='seconds of attract mode to watch')
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)

    def call(path: str, body: bytes | None = None, timeout: float = 30) -> bytes:
        for attempt in range(3):
            try:
                request = urllib.request.Request(args.url + path, data=body, method='GET' if body is None else 'POST')
                return urllib.request.urlopen(request, timeout=timeout).read()
            except urllib.error.HTTPError as exc:
                raise SystemExit(f'{path}: {exc.code} {exc.read()[:200]!r}')
            except OSError:
                if attempt == 2:
                    raise
                time.sleep(1)
        raise AssertionError

    samples: list[dict] = []

    def sample(what: str) -> dict:
        r = json.loads(call('/api/runtime'))
        row = {'what': what, 'up': r['uptime_ms'], 'frames': r['diag']['frame_count'], 'cart': r['cart']['name'],
               'heap': r['heap_free'], 'underruns': r['audio']['underruns']}
        samples.append(row)
        return row

    def key(name: str, hold: int = 120, wait: float = 0.35) -> None:
        call('/api/key', json.dumps({'action': 'press', 'keys': [name], 'hold_ms': hold}).encode())
        time.sleep(wait)

    def shot(name: str) -> None:
        (args.out / f'{name}.bmp').write_bytes(call('/api/screenshot.bmp'))

    slots = {g['slot']: g for g in json.loads(call('/api/games'))}
    held = slots[args.slot]
    if held['stored'] and held['name'] != 'Space Fall':
        raise SystemExit(f"{args.slot} holds {held['name']!r}: choose an empty slot")
    print('upload:', call(f'/api/games?slot={args.slot}', args.cart.read_bytes(), 90).decode().strip())
    print('select:', call(f'/api/games/select?slot={args.slot}', b'').decode().strip())
    time.sleep(3)
    first = sample('title')
    shot('title')
    key('A')                       # START GAME
    t0 = time.monotonic()
    while time.monotonic() - t0 < 20:
        key('LEFT' if int((time.monotonic() - t0) / 1.5) % 2 else 'RIGHT', 500, 0.1)
        key('A', 100, 0.2)
        if len(samples) < 5 and time.monotonic() - t0 > 5 * len(samples):
            sample('game')
    shot('game')
    key('B')                       # smart bomb
    sample('game')
    key('C', wait=0.6)             # pause menu, then QUIT
    shot('pause')
    key('DOWN'); key('DOWN'); key('A', wait=1)
    key('DOWN'); key('A', wait=5)  # NET SQUADRON
    shot('lobby')
    sample('lobby')
    key('B', wait=1)
    t0, n = time.monotonic(), 0
    while time.monotonic() - t0 < args.tour:
        time.sleep(5)
        sample('attract')
        n += 1
        if n % 2 == 0:
            shot(f'attract-{n * 5:03d}s')
    if args.restore:
        print('restore:', call(f'/api/games/select?slot={args.restore}', b'').decode().strip())

    rates = [(b['frames'] - a['frames']) * 1000 / (b['up'] - a['up'])
             for a, b in zip(samples, samples[1:]) if b['up'] > a['up']]
    checks = [
        ('Space Fall ran throughout', all(s['cart'] == 'Space Fall' for s in samples), f'{len(samples)} samples'),
        ('no restart', all(b['up'] > a['up'] for a, b in zip(samples, samples[1:])), f"uptime {samples[-1]['up'] // 1000} s"),
        ('frame rate', min(rates) > 27, f'min {min(rates):.1f}, mean {sum(rates) / len(rates):.1f} fps'),
        ('no audio underruns', samples[-1]['underruns'] == first['underruns'],
         f"{first['underruns']} -> {samples[-1]['underruns']}"),
        ('heap stable', samples[-1]['heap'] > first['heap'] - 16384, f"{first['heap']} -> {samples[-1]['heap']} bytes"),
    ]
    (args.out / 'report.json').write_text(json.dumps({'samples': samples, 'checks': checks}, indent=1) + '\n')
    for name, ok, detail in checks:
        print('PASS' if ok else 'FAIL', name, '-', detail)
    return 0 if all(c[1] for c in checks) else 1


if __name__ == '__main__':
    sys.exit(main())
