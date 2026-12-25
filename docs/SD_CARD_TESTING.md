# Testing a microSD card with Space Fall

Space Fall uses every microSD call of the PRG32 ABI (1.19 files, 1.20
`prg32_sd_eof`). It is meant as a ready test cartridge for the card socket of
the ESP32-P4 boards.

## What you need

| Item | Requirement |
|---|---|
| Board | An ESP32-P4 profile with a card socket: `p4devkit1_ili9341`, `p4devkit1_lt8912b` or `p4pc_olimex_hdmi`. The ESP32-C6 boards and QEMU have no socket: the game runs there and reports `NO MICROSD CARD`. |
| Firmware | Built from current PRG32 `main` (ABI 1.20, hash `0x5aa3dfdd`): `python3 -m prg32 esp32p4 build`, then `flash`. The tagged releases v1.9.0 (ABI 1.17) and v1.9.1 (ABI 1.18) have no microSD calls and refuse the cartridge. |
| Card | FAT32 (or FAT12/16). exFAT is not supported: format SDXC cards (64 GB and up) as FAT32. PRG32 never formats a card. |

## Prepare the card

Copy the contents of `dist/sdcard/` to the root of the card:

```text
PRG32/
  CARTS/spacefall.prg32                          the cartridge
  DATA/org.riscv-prg32.spacefall/HISCORE.TXT     a seed hall of fame
```

The seed `HISCORE.TXT` has one entry, `SDC 0050000`. When the game reads the
card at start-up that entry appears at the top of HALL OF FAME: the first
proof that mounting, opening, reading and end of file work.

## Run it

1. Insert the card and power the board. In PRG32 SETUP choose MICROSD CARD,
   select `spacefall.prg32`, and press A to run it from the card (or SELECT,
   COPY TO SLOT, to store it in a flash slot). You can also upload it over
   USB: `python3 -m prg32 esp32p4 upload dist/spacefall-esp32c6.prg32 --port PORT`.
2. The title screen shows `MICROSD READY  n FILES` (green card) or
   `NO MICROSD CARD` (grey). The game re-checks the card every 3 seconds.
3. Choose **CARD CHECK**. Each line is one test:

| Line | What it does |
|---|---|
| CARD MOUNTED | `prg32_sd_available()` returns 1 |
| LIST | `prg32_sd_list()` until `NOT_FOUND`; files and total KB |
| WRITE | creates `SDTEST.BIN`, writes 32 KB in 512-byte chunks, closes; KB/s |
| SIZE | `prg32_sd_size()` is 32768 |
| VERIFY | reads it back in 512-byte chunks and compares every byte; KB/s |
| EOF | at the end `prg32_sd_eof()` is 0, a read returns 0, then eof is 1 (ABI 1.20) |
| SEEK+READ | seek to 12345, eof cleared, 64 bytes match |
| APPEND | appends 100 bytes; the size becomes 32868 |
| ERROR CODES | `../ESCAPE` and `CON` give `NAME`, `MISSING.DAT` gives `NOT_FOUND`, a write on a read handle gives `INVALID` |
| 4 HANDLES | four opens succeed, the fifth gives `TOO_MANY` |
| DELETE | removes `SDTEST.BIN`; its size is then `NOT_FOUND` |
| LOG FILE | appends one line to `CARDTEST.LOG` |

A good card shows `12 PASSED 0 FAILED`. A failed step names the error
(`IO`, `FULL`, `UNAVAILABLE`...). A: run again (the log grows a line each
time), B: back (also cancels and removes `SDTEST.BIN`). Taking the card out
during the test makes the remaining steps fail cleanly; nothing is left open.

4. Play a game. During play press **D** for an instant screenshot, or pause
   (START, or C on boards without START) and choose SNAPSHOT. Each one is a
   320x240 16-bit BMP, `SHOT0001.BMP`, `SHOT0002.BMP`... (153,666 bytes).
5. After the game (and the initials), the game writes the hall of fame to
   flash and to the card. The title line then reads `SAVED TO CARD`.

## Files the game writes

All in `PRG32/DATA/org.riscv-prg32.spacefall/`:

| File | Content |
|---|---|
| `HISCORE.TXT` | the hall of fame as text; read back and merged at start-up, so you can edit it on a computer |
| `STATS.BIN` | 32 bytes: `SFST`, games, shots, hits, seconds, best stage, best score, checksum |
| `FLIGHTS.LOG` | one line per game: score, stage, shots, hits, time (append mode) |
| `CARDTEST.LOG` | one line per CARD CHECK: passes, failures, write and read times |
| `SHOTnnnn.BMP` | screenshots |

Put the card in a computer afterwards: the files should open there, and
`FLIGHTS.LOG` and `CARDTEST.LOG` should have one line per game and per check.

## Without a card

The hall of fame and statistics are kept in flash save slot 0, so nothing is
lost. Screenshots report `NO MICROSD CARD`.

## Checked so far

- Host tests (`tests/run.sh`, AddressSanitizer and UBSan) run every step above
  against a simulated card that follows the ABI's rules, including a card
  pulled out mid-test: 178 checks pass.
- On PRG32's QEMU firmware (ABI 1.20, no socket) the cartridge boots, plays
  its music, runs the demo, and CARD CHECK, snapshots and saves report
  `NO MICROSD CARD`.
- It has not yet run with a real card: PRG32's own docs say the same of the
  firmware's microSD support. Your run is the first hardware test.
