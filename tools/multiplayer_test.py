#!/usr/bin/env python3
"""Two QEMU consoles in one Space Fall room, against a local server.

Start a PRG32 Multiplayer Server first (PRG32-Multiplayer-Server: npm start,
127.0.0.1:8081), with ESP-IDF's export.sh sourced, then:

    python3 tools/multiplayer_test.py --mode squad --out build/net-squad
    python3 tools/multiplayer_test.py --mode duel --out build/net-duel

Both consoles boot from their own flash copy with an erased NVS, open the
lobby, get ready, and fly with a scripted left-right-fire pattern. A silent
observer records what the server relays. The test passes when both launch,
both publish PLAY with moving ships and rising scores, and the server reports
no error; screenshots of the lobby and the flight go to --out.
"""
from __future__ import annotations

import argparse
import base64
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path
from urllib.parse import urlparse

HERE = Path(__file__).resolve().parents[1]
SDK = Path(os.environ.get("PRG32_ROOT", HERE.parent / "PRG32")).resolve()
ROOMS = {"squad": "spacefall-squad-v2", "duel": "spacefall-duel-v2"}
NVS_OFFSET, NVS_SIZE = 0x9000, 0x6000
sys.path.insert(0, str(HERE / "tools"))
from capture_preview import compiled_server  # noqa: E402


class WebSocket:
    """Minimal RFC 6455 client: masked text frames out, text frames in."""

    def __init__(self, url: str, timeout: float = 5.0) -> None:
        u = urlparse(url)
        self.sock = socket.create_connection((u.hostname, u.port or 80), timeout)
        key = base64.b64encode(os.urandom(16)).decode()
        self.sock.sendall((f"GET {u.path or '/'} HTTP/1.1\r\nHost: {u.netloc}\r\nUpgrade: websocket\r\n"
                           f"Connection: Upgrade\r\nSec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        self.buf = b""
        while b"\r\n\r\n" not in self.buf:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError("closed during upgrade")
            self.buf += chunk
        head, self.buf = self.buf.split(b"\r\n\r\n", 1)
        if b" 101 " not in head.split(b"\r\n", 1)[0]:
            raise ConnectionError(head[:80])

    def send(self, msg: dict) -> None:
        data = json.dumps(msg).encode()
        mask = os.urandom(4)
        head = struct.pack("!BB", 0x81, 0x80 | len(data)) if len(data) < 126 else struct.pack("!BBH", 0x81, 0xFE, len(data))
        self.sock.sendall(head + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))

    def _need(self, n: int) -> bytes:
        while len(self.buf) < n:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError("closed")
            self.buf += chunk
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def receive(self) -> dict | None:
        a, b = self._need(2)
        n = b & 0x7F
        if n == 126:
            n = struct.unpack("!H", self._need(2))[0]
        elif n == 127:
            n = struct.unpack("!Q", self._need(8))[0]
        payload = self._need(n)
        return json.loads(payload) if a & 0x0F == 1 else None


def observe(url: str, room: str, samples: list, errors: list, stop: threading.Event) -> None:
    ws = WebSocket(url)
    ws.sock.settimeout(1.0)
    ws.send({"type": "join", "signature": room, "protocol": "prg32-multiplayer-1.0"})
    last_ping = time.monotonic()
    while not stop.is_set():
        if time.monotonic() - last_ping > 5:
            ws.send({"type": "ping"})
            last_ping = time.monotonic()
        try:
            m = ws.receive()
        except (socket.timeout, TimeoutError):
            continue
        if not m:
            continue
        if m.get("type") == "peer":
            samples.append({"t": time.monotonic(), **{k: m.get(k) for k in ("player_id", "x", "y", "sprite", "flags", "platform")}})
        elif m.get("type") == "error":
            errors.append(m.get("code", "?"))
    ws.sock.close()


class Console:
    def __init__(self, n: int, out: Path, args: argparse.Namespace) -> None:
        self.n = n
        self.dir = out / f"qemu{n}"
        self.dir.mkdir(parents=True, exist_ok=True)
        self.flash = self.dir / "flash.bin"
        shutil.copy2(args.firmware_dir / "qemu_flash.bin", self.flash)
        shutil.copy2(args.firmware_dir / "qemu_efuse.bin", self.dir / "efuse.bin")
        with self.flash.open("r+b") as f:   # new multiplayer identity
            f.seek(NVS_OFFSET)
            f.write(b"\xff" * NVS_SIZE)
        subprocess.run([sys.executable, "-m", "prg32", "qemu", "upload", str(args.cart.resolve()), "--flash", str(self.flash)],
                       cwd=SDK, check=True, stdout=subprocess.DEVNULL)
        self.console_port = 4500 + n * 10
        self.monitor_port = 4501 + n * 10
        nic = "user,model=open_eth"
        target = compiled_server(args.firmware_dir)
        if target:
            o = target.split(":")[0].split(".")
            nic += f",net={'.'.join(o[:3])}.0/24,guestfwd=tcp:{target}-cmd:nc {args.mp_server.replace(':', ' ')}"
        cmd = ["qemu-system-riscv32", "-M", "esp32c3", "-m", "4M",
               "-drive", f"file={self.flash},if=mtd,format=raw",
               "-drive", f"file={self.dir / 'efuse.bin'},if=none,format=raw,id=efuse",
               "-global", "driver=nvram.esp32c3.efuse,property=drive,value=efuse",
               "-global", "driver=timer.esp32c3.timg,property=wdt_disable,value=true",
               "-nic", nic, "-display", "sdl",
               "-monitor", f"tcp:127.0.0.1:{self.monitor_port},server=on,wait=off",
               "-serial", f"tcp::{self.console_port},server=on,wait=off,nodelay=on",
               "-serial", f"tcp:127.0.0.1:{4502 + n * 10},server=on,wait=off,nodelay=on"]   # audio: no player
        self.proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=(self.dir / "qemu.log").open("wb"))
        self.log = bytearray()
        end = time.monotonic() + 20
        while True:
            try:
                self.sock = socket.create_connection(("127.0.0.1", self.console_port), 1)
                break
            except OSError:
                if time.monotonic() > end or self.proc.poll() is not None:
                    raise RuntimeError(f"console {n} did not start")
                time.sleep(0.2)
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self) -> None:
        self.sock.settimeout(0.5)
        while self.proc.poll() is None:
            try:
                d = self.sock.recv(4096)
            except (TimeoutError, OSError):
                continue
            if not d:
                return
            self.log.extend(d)

    def keys(self, k: str, repeat: int = 1, gap: float = 0.1) -> None:
        """Send k repeat times. A byte holds its button 120 ms, so repeats
        0.1 s apart are one long press; use gap >= 0.3 for separate presses."""
        for _ in range(repeat):
            self.sock.sendall(k.encode())
            time.sleep(gap)

    def wait_for(self, text: bytes, seconds: float) -> bool:
        end = time.monotonic() + seconds
        while text not in self.log:
            if time.monotonic() > end:
                return False
            time.sleep(0.1)
        return True

    def monitor(self, command: str) -> str:
        with socket.create_connection(("127.0.0.1", self.monitor_port), 5) as s:
            s.settimeout(0.5)
            s.sendall(command.encode() + b"\n")
            time.sleep(0.3)
            reply = b""
            try:
                while True:
                    c = s.recv(65536)
                    if not c:
                        break
                    reply += c
            except (TimeoutError, OSError):
                pass
        return reply.decode("latin1")

    def dump(self, addr: int, size: int) -> bytes:
        raw = self.dir / "dump.bin"
        raw.unlink(missing_ok=True)
        self.monitor(f'pmemsave 0x{addr:x} {size} "{raw}"')
        for _ in range(30):
            if raw.exists() and raw.stat().st_size == size:
                return raw.read_bytes()
            time.sleep(0.1)
        return b""

    def screenshot(self, symbols: dict[str, int], png: Path) -> None:
        """The 320x200 game area: 8-bit indices and an RGB565 palette."""
        pixels = self.dump(symbols["g_game_fb"], 320 * 200)
        pal = self.dump(symbols["g_palette"], 512)
        if len(pixels) != 64000 or len(pal) != 512:
            print(f"console {self.n}: framebuffer not readable")
            return
        rgb = []
        for k in range(0, 512, 2):
            v = pal[k] | pal[k + 1] << 8
            rgb.append(bytes(((v >> 11) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31)))
        subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "320x200",
                        "-i", "-", "-vf", "scale=640:400:flags=neighbor", str(png)],
                       input=b"".join(rgb[p] for p in pixels), check=False)

    def close(self) -> None:
        try:
            self.sock.close()
        finally:
            self.proc.terminate()
            self.proc.wait(timeout=10)
            (self.dir / "console.log").write_bytes(bytes(self.log))


def framebuffer_symbols(elf: Path) -> dict[str, int]:
    nm = shutil.which("riscv32-esp-elf-nm") or "nm"
    found = {}
    for line in subprocess.check_output([nm, str(elf)], text=True).splitlines():
        p = line.split()
        if len(p) == 3 and p[2] in ("g_game_fb", "g_palette"):
            found[p[2]] = int(p[0], 16)
    if len(found) != 2:
        raise SystemExit("framebuffer symbols not found in " + str(elf))
    return found


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cart", type=Path, default=HERE / "build/spacefall-qemu.prg32")
    ap.add_argument("--firmware-dir", type=Path, default=SDK / "build-qemu")
    ap.add_argument("--mp-server", default="127.0.0.1:8081")
    ap.add_argument("--mode", choices=sorted(ROOMS), default="squad")
    ap.add_argument("--duration", type=float, default=25.0)
    ap.add_argument("--first", type=int, default=1, help="number of the first console (sets its ports)")
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=True)
    samples: list = []
    errors: list = []
    stop = threading.Event()
    threading.Thread(target=observe, args=(f"ws://{args.mp_server}/", ROOMS[args.mode], samples, errors, stop),
                     daemon=True).start()
    consoles: list[Console] = []
    symbols = framebuffer_symbols(args.firmware_dir / "PRG32.elf")
    try:
        consoles = [Console(args.first, args.out, args), Console(args.first + 1, args.out, args)]
        for c in consoles:
            if not c.wait_for(b"QEMU keyboard input enabled", 60):
                raise SystemExit(f"console {c.n} did not reach the setup menu")
        time.sleep(3)
        for c in consoles:   # PRG32 SETUP: RUN CARTRIDGE -> cart0
            for _ in range(4):
                c.keys("h", 3)
                time.sleep(2)
                if b"loaded cartridge" in c.log:
                    break
        time.sleep(1.5)
        for c in consoles:   # NET SQUADRON is one below START GAME, NET DUEL two
            c.keys("s", 1 if args.mode == "squad" else 2, gap=0.4)
            c.keys("h")
        time.sleep(8)        # admission to the room
        for c in consoles:
            c.keys("h")
        time.sleep(1.5)
        consoles[0].screenshot(symbols, args.out / "lobby.png")
        t0, shots = time.monotonic(), 0
        while time.monotonic() - t0 < args.duration:
            el = time.monotonic() - t0
            for i, c in enumerate(consoles):
                c.keys("d" if int(el / 1.5 + i) % 2 else "a", gap=0.0)
                c.keys("h", gap=0.0)
            time.sleep(0.2)
            if el > 9 + shots * 7 and shots < 2:
                shots += 1
                for i, c in enumerate(consoles):
                    c.screenshot(symbols, args.out / f"flight{shots}-console{i + 1}.png")
    finally:
        stop.set()
        for c in consoles:
            c.close()
    ids = sorted({s["player_id"] for s in samples})
    play = {p: [s for s in samples if s["player_id"] == p and s["flags"] & 7 == 2] for p in ids}
    fly = [p for p in ids if len(play[p]) > 20]
    xs = {p: len({s["x"] & 511 for s in play[p]}) for p in fly}
    score = {p: max(s["sprite"] for s in play[p]) * 10 for p in fly}
    checks = [
        ("both consoles are in the room", len(ids) == 2, f"players {ids}, {len(samples)} snapshots"),
        ("both fly", len(fly) == 2, f"PLAY snapshots {[len(play[p]) for p in ids]}"),
        ("both ships move", len(xs) == 2 and all(n > 10 for n in xs.values()), f"positions {xs}"),
        ("both score", len(score) == 2 and all(score.values()), f"scores {score}"),
        ("no server errors", not errors, ", ".join(errors) or "none"),
    ]
    (args.out / "report.json").write_text(json.dumps(
        {"room": ROOMS[args.mode], "checks": [{"name": n, "passed": ok, "detail": d} for n, ok, d in checks]}, indent=2) + "\n")
    for n, ok, d in checks:
        print(f"{'PASS' if ok else 'FAIL'}  {n}: {d}")
    return 0 if all(c[1] for c in checks) else 1


if __name__ == "__main__":
    sys.exit(main())
