# Space Fall

An original formation shooter for the [PRG32](../PRG32) RISC-V console, in
the tradition of the golden-age arcade shooters, and a ready test cartridge
for the microSD card (PRG32 ABI 1.20).

![Title](assets/screenshots/title.png) ![Capture](assets/screenshots/captured.png)

![Queen](assets/screenshots/boss1.png) ![Tyrant](assets/screenshots/boss4.png)

## The game

- Aliens fly in on curved paths and assemble in formation, then peel off to
  dive. **Mites** loop back, **hornets** swerve down, **wardens** take two
  hits, lead escorts, or cast a **gravity snare** that captures your fighter.
- Shoot a warden while it dives to free your captured ship and fly a **twin
  ship** with double fire. Destroy the warden in formation instead and the
  captured ship turns against you (1,000 points to shoot it down).
- **Four sectors** of five stages: fight, fight, bonus star gate (40 targets,
  10,000 points for a perfect run), fight, **boss**. After stage 20 it all
  starts again, harder.

| Sector | Boss | Attacks |
|---|---|---|
| Outer Rim | Hive Queen | aimed volleys, hatches mites |
| Crimson Nebula | Crimson Claw | bullet fans, a dash at your ship |
| Ice Belt | Frost Eye | spirals, a laser (the thin line warns you) |
| The Stargate | Gate Tyrant | all but the dash and the hatching |

- **Capsules:** R rapid fire, S spread shot, shield (takes one hit), bomb.
- **Chains:** kills less than two seconds apart multiply the points: x2 from
  8, x3 from 16, x4 from 24.
- Extra ships at 30,000 and 120,000 points and every 180,000 after.

Scoring: mite 50 (100 diving), hornet 80 (160), warden 150 (400 diving, 800
with one escort, 1600 with two), meteor 200, captive turned hostile 1000,
boss 5,000 to 20,000.

## Network play

Every console flies its own fight; `prg32-multiplayer-1.0` relays the pilots.
Set Wi-Fi and the server in PRG32 SETUP, choose a mode on the title, press A
when ready. The flight starts when everyone is.

- **NET SQUADRON** (`spacefall-squad-v2`): wingmen on your stage are visible
  and their shots hit your aliens, bosses take everyone's damage, and a pilot
  without ships returns when the squadron clears a stage. You can join a
  squadron already in flight.
- **NET DUEL** (`spacefall-duel-v2`): every sixth kill of a chain drops a
  meteor on each rival. The last pilot flying wins.

The pause menu does not stop a network flight.

## Controls

| Input | Action |
|---|---|
| LEFT / RIGHT, or an analog stick | Move |
| A | Fire (hold for autofire) |
| B | Smart bomb; back in menus |
| START, or C | Pause: RESUME, SNAPSHOT, QUIT (C for boards without START, such as the ESP32-P4 DevKit) |
| D | Instant microSD screenshot during play |
| UP / DOWN | Menus, initials |

## microSD

High scores (`HISCORE.TXT`, read back and merged), lifetime statistics
(`STATS.BIN`), a flight log (`FLIGHTS.LOG`), BMP screenshots, and **CARD
CHECK**, a self-test of every microSD call. See
[docs/SD_CARD_TESTING.md](docs/SD_CARD_TESTING.md) for the step-by-step test.

**Firmware:** PRG32 with ABI 1.20. Releases v1.9.0 and v1.9.1 predate it and
refuse this cartridge. Only the ESP32-P4 profiles have a card socket.

## What is in `dist/`

| File | Use |
|---|---|
| `spacefall-esp32c6.prg32` | the portable cartridge for ESP32-C6 and ESP32-P4 boards (128 KiB profile) |
| `spacefall-qemu.prg32` | the same for PRG32's QEMU firmware |
| `spacefall-store-2.0.0.zip` (+ `.sha256`) | Cartridge Store bundle: manifest, icon, splash, QEMU preview video, both cartridges. The Store puts the icon and splash inside each cartridge, so they are small and the bundle tool checks that the result still fits 128 KiB |
| `sdcard/` | copy onto the root of a FAT32 card: `PRG32/CARTS/spacefall.prg32` and a seed `HISCORE.TXT` |
| `cartridges.sha256` | checksums of the cartridges |

## Building

Requires the PRG32 checkout beside this folder (or `PRG32_ROOT`), Python 3
with Pillow, and the ESP-IDF RISC-V toolchain (`riscv32-esp-elf`).

```bash
./tests/run.sh
```

```bash
./publish-store.sh
```

`publish-store.sh` runs the host tests, regenerates the store art, builds both
cartridges and writes everything in `dist/`. `./build.sh` alone builds one
cartridge (`PRG32_ARCHITECTURE=esp32c6` or `qemu`).

With Espressif's QEMU and ffmpeg on `PATH`, record a new preview:

```bash
python3 tools/capture_preview.py
```

and test network play with two emulated consoles against a local
PRG32-Multiplayer-Server (`npm start`):

```bash
python3 tools/multiplayer_test.py --mode squad --out build/net-squad
```

## Sources

| Path | Content |
|---|---|
| `src/game.c` | the game: one portable C99 translation unit |
| `src/boss.c`, `src/net.c` | bosses and network play, included by `game.c` |
| `tools/generate_art.py` | original pixel art: sprites (rotated in 16 headings), explosions, logo, planets, nebulae, 2-bit font → `src/art.c` |
| `tools/boss_art.py` | the four bosses |
| `tools/compose_music.py` | the four-channel ProTracker MOD, eleven songs → `src/music.c` |
| `tools/generate_sfx.py` | 17 synthesized sound effects → `audio/` |
| `tools/make_store_art.py` | icon, splash and screenshots |
| `tests/` | host harness that simulates the screen, audio, flash saves and the network room and the microSD card |

All art, music and sound are original and generated by these scripts.

## License

MIT. See [LICENSE](LICENSE).
