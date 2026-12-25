#!/usr/bin/env python3
"""Record assets/preview.mp4 from the PRG32 QEMU console: real video, real sound.

Boots a copy of the PRG32 QEMU flash with the QEMU cartridge in cart0, reads
the emulated panel's memory through the QEMU monitor 30 times per second of
the firmware's own 22050 Hz PCM stream, and muxes both. Nothing is
synthesized offline and no screen-recording permission is needed.

Space Fall's attract mode needs no input: the title, then the autopilot tours
the four sectors and their bosses. --keys "SECONDS:KEY,..." adds key presses
(h=A j=B a/d/w/s=direction, as the PRG32 QEMU keyboard).

Needs Espressif's QEMU on PATH (source ESP-IDF's export.sh), ffmpeg, and
PRG32 built with `python3 -m prg32 qemu build`.
"""

from __future__ import annotations

import argparse
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
SDK = Path(os.environ.get("PRG32_ROOT", HERE.parent / "PRG32")).resolve()
RATE = 22_050
AUDIO_PORT = 4421
CONSOLE_PORT = 4422
MONITOR_PORT = 4423
VRAM = 0x20000000        # QEMU's virtual RGB panel, RGB565, 320x240
VRAM_BYTES = 320 * 240 * 2

SCRIPT: list[tuple[float, str]] = []


def compiled_server(firmware_dir: Path) -> str | None:
    """host:port of CONFIG_PRG32_MULTIPLAYER_SERVER_URL in the QEMU firmware build."""
    cfg = firmware_dir / "config/sdkconfig.h"
    if not cfg.exists():
        return None
    for line in cfg.read_text().splitlines():
        if "CONFIG_PRG32_MULTIPLAYER_SERVER_URL" in line and '"' in line:
            url = line.split('"')[1]
            return url.split("://", 1)[-1].split("/", 1)[0]
    return None


def nic_option(args: argparse.Namespace) -> str:
    """QEMU user network. The firmware can stall while it keeps reconnecting to
    an unreachable room server, so the compiled server address is forwarded
    to a local PRG32 Multiplayer Server (--mp-server) when one is given."""
    nic = "user,model=open_eth"
    target = compiled_server(args.firmware_dir)
    if args.mp_server and target and ":" in target:
        host, port = args.mp_server.rsplit(":", 1)
        # guestfwd needs the forwarded address inside the emulated network,
        # so the user network takes the /24 of the compiled server address.
        octets = target.split(":")[0].split(".")
        if len(octets) == 4 and all(o.isdigit() for o in octets):
            nic += f",net={'.'.join(octets[:3])}.0/24"
        nic += f",guestfwd=tcp:{target}-cmd:nc {host} {port}"
    return nic


class Stall(RuntimeError):
    """The emulator stopped producing audio/video before the capture finished."""


def connect(port: int, proc: subprocess.Popen, timeout: float = 20) -> socket.socket:
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if proc.poll() is not None:
            raise RuntimeError(f"QEMU exited early ({proc.returncode})")
        s = socket.socket()
        s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        try:
            s.connect(("127.0.0.1", port))
            return s
        except ConnectionRefusedError:
            s.close()
            time.sleep(0.1)
    raise TimeoutError(f"port {port}")


class Panel:
    """The emulated panel, read with the monitor's pmemsave command."""

    def __init__(self, proc: subprocess.Popen, path: Path) -> None:
        self.path = path
        self.sock = connect(MONITOR_PORT, proc)
        self.sock.settimeout(10)
        self.prompt()

    def prompt(self) -> None:
        data = b""
        while b"(qemu) " not in data:
            part = self.sock.recv(4096)
            if not part:
                raise Stall("QEMU monitor closed")
            data = data[-16:] + part

    def frame(self) -> bytes:
        self.sock.sendall(f'pmemsave 0x{VRAM:x} {VRAM_BYTES} "{self.path}"\n'.encode())
        self.prompt()
        data = self.path.read_bytes()
        if len(data) != VRAM_BYTES:
            raise Stall("short read of the panel memory")
        return data


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--cart", type=Path, default=HERE / "build/spacefall-qemu.prg32")
    ap.add_argument("--duration", type=float, default=96.0)
    ap.add_argument("--warmup", type=float, default=8.0)
    ap.add_argument("--fps", type=int, default=30)
    ap.add_argument("--out", type=Path, default=HERE / "assets/preview.mp4")
    ap.add_argument("--keep", type=Path, help="keep raw video, audio and console log here")
    ap.add_argument("--attempts", type=int, default=4,
                    help="retry a run whose emulator stalls (QEMU firmware can freeze while its "
                         "multiplayer client reconnects to an unreachable room server)")
    ap.add_argument("--firmware-dir", type=Path, default=SDK / "build-qemu",
                    help="directory holding qemu_flash.bin, qemu_efuse.bin (and config/sdkconfig.h)")
    ap.add_argument("--mp-server", default="127.0.0.1:8081",
                    help="local PRG32 Multiplayer Server (host:port) that receives the firmware's compiled "
                         "server address; empty string to disable")
    ap.add_argument("--keys", help="override the tap script, e.g. '6:h,8:d'")
    args = ap.parse_args()
    if args.keys:
        SCRIPT[:] = sorted((float(t), k) for t, k in (item.split(":") for item in args.keys.split(",")))
    for attempt in range(1, args.attempts + 1):
        try:
            capture(args)
            return
        except Stall as exc:
            print(f"attempt {attempt}/{args.attempts}: {exc}", file=sys.stderr)
    raise SystemExit("capture failed: emulator stalled on every attempt")


def capture(args: argparse.Namespace) -> None:
    ffmpeg = shutil.which("ffmpeg") or sys.exit("ffmpeg is required")

    with tempfile.TemporaryDirectory(prefix="spacefall-preview-") as tmp_name:
        tmp = Path(args.keep).resolve() if args.keep else Path(tmp_name)
        tmp.mkdir(parents=True, exist_ok=True)
        flash, efuse = tmp / "flash.bin", tmp / "efuse.bin"
        shutil.copy2(args.firmware_dir / "qemu_flash.bin", flash)
        shutil.copy2(args.firmware_dir / "qemu_efuse.bin", efuse)
        subprocess.run([sys.executable, "-m", "prg32", "qemu", "upload", str(args.cart.resolve()),
                        "--flash", str(flash)], cwd=SDK, check=True)
        cmd = ["qemu-system-riscv32", "-M", "esp32c3", "-m", "4M",
               "-drive", f"file={flash},if=mtd,format=raw",
               "-drive", f"file={efuse},if=none,format=raw,id=efuse",
               "-global", "driver=nvram.esp32c3.efuse,property=drive,value=efuse",
               "-global", "driver=timer.esp32c3.timg,property=wdt_disable,value=true",
               "-nic", nic_option(args),          # required: the firmware aborts without its NIC
               "-display", "sdl,show-cursor=off",
               "-monitor", f"tcp:127.0.0.1:{MONITOR_PORT},server=on,wait=off",
               "-serial", f"tcp::{CONSOLE_PORT},server=on,wait=off,nodelay=on",
               "-serial", f"tcp::{AUDIO_PORT},server=on,wait=on,nodelay=on"]
        proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=(tmp / "qemu.log").open("wb"))
        pcm = bytearray()
        total = round(args.duration * RATE) * 2
        recording, done = threading.Event(), threading.Event()

        def audio() -> None:
            s = connect(AUDIO_PORT, proc)
            s.sendall(b"K")
            nxt = time.monotonic() + 0.02
            while proc.poll() is None and len(pcm) < total:
                chunk = bytearray()
                while len(chunk) < 882:
                    part = s.recv(882 - len(chunk))
                    if not part:
                        done.set()
                        return
                    chunk.extend(part)
                if recording.is_set():
                    pcm.extend(chunk[:total - len(pcm)])
                delay = nxt - time.monotonic()
                if delay > 0:
                    time.sleep(delay)
                nxt += 0.02
                s.sendall(b"K")
            done.set()

        th = threading.Thread(target=audio, daemon=True)
        th.start()
        console = connect(CONSOLE_PORT, proc)
        log = bytearray()

        def reader() -> None:
            console.settimeout(0.2)
            while proc.poll() is None:
                try:
                    data = console.recv(4096)
                except (TimeoutError, OSError):
                    continue
                if not data:
                    return
                log.extend(data)

        threading.Thread(target=reader, daemon=True).start()
        video = None
        lossless = tmp / "panel.mkv"
        try:
            # Firmware boots to PRG32 SETUP: RUN CARTRIDGE -> cart0.
            # Wait for the PRG32 SETUP menu (boot time varies with host load),
            # then RUN CARTRIDGE -> cart0 until the cartridge reports loading.
            end = time.monotonic() + 60
            while b"QEMU keyboard input enabled" not in log:
                if time.monotonic() > end:
                    raise Stall("firmware did not reach the setup menu")
                time.sleep(0.1)
            time.sleep(args.warmup / 2)
            for _ in range(4):
                for key in "hh":   # menu waits for release between presses
                    for _ in range(3):
                        console.sendall(key.encode())
                        time.sleep(0.03)
                    time.sleep(2.0)
                if b"loaded cartridge" in log:
                    break
            else:
                raise Stall("cartridge did not start")
            time.sleep(args.warmup / 2)
            panel = Panel(proc, tmp / "panel.rgb565")
            video = subprocess.Popen([ffmpeg, "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb565le",
                                      "-s", "320x240", "-r", str(args.fps), "-i", "-", "-vf", "crop=320:200:0:20",
                                      "-c:v", "ffv1", str(lossless)], stdin=subprocess.PIPE)
            recording.set()
            # Frames and keys both follow the emulator's audio clock, so sound,
            # picture and input stay together however fast QEMU runs.
            event, frames, late = 0, 0, 0
            want = round(args.duration * args.fps)
            started = time.monotonic()
            while frames < want:
                if proc.poll() is not None or time.monotonic() - started > args.duration * 2 + 30:
                    raise Stall("emulator stopped producing audio")
                t = len(pcm) / 2 / RATE
                while event < len(SCRIPT) and SCRIPT[event][0] <= t:
                    console.sendall(SCRIPT[event][1].encode())
                    event += 1
                due = want if done.is_set() else int(t * args.fps)
                if frames < due:
                    data = panel.frame()
                    late += due - frames - 1
                    while frames < due:      # a missed instant repeats the picture
                        video.stdin.write(data)
                        frames += 1
                time.sleep(0.002)
            video.stdin.close()
            if video.wait(timeout=60) != 0:
                raise SystemExit("ffmpeg could not store the frames")
            print(f"{frames} frames, {late} repeated; {time.monotonic() - started:.1f} s of wall time")
        finally:
            if video and video.poll() is None:
                video.kill()
            console.close()
            proc.terminate()
            proc.wait(timeout=10)
            (tmp / "console.log").write_bytes(bytes(log))
        if len(pcm) < total * 0.98:
            raise Stall(f"PCM capture short: {len(pcm) / 2 / RATE:.2f}s (emulator stalled)")
        peak = max((abs(v) for v in struct.unpack(f"<{len(pcm) // 2}h", bytes(pcm))), default=0)
        gain = min(8.0, 29204 / peak) if peak else 1.0
        wav = tmp / "audio.wav"
        with wave.open(str(wav), "wb") as w:
            w.setparams((1, 2, RATE, len(pcm) // 2, "NONE", "not compressed"))
            w.writeframes(bytes(pcm))
        subprocess.run([ffmpeg, "-y", "-loglevel", "error", "-i", str(lossless), "-i", str(wav),
                        "-t", str(args.duration), "-r", str(args.fps),
                        # One fixed gain to -1 dBFS peak: the mix stays the console's own.
                        "-af", f"volume={gain:.4f},apad",
                        "-c:v", "libx264", "-preset", "slow", "-crf", "16", "-pix_fmt", "yuv420p",
                        "-vf", "scale=960:600:flags=neighbor", "-c:a", "aac", "-b:a", "160k", "-movflags", "+faststart", str(args.out)],
                       check=True)
        print(f"preview {args.out} ({len(pcm) / 2 / RATE:.2f}s PCM)")


if __name__ == "__main__":
    main()
