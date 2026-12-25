#!/bin/sh
# Build Space Fall: regenerate the art, music and sound effects, check the C
# source, compile the portable cartridge with the PRG32 SDK, and attach the
# Store metadata (whose application id names the cartridge's microSD folder).
#
#   ./build.sh                          ESP32-C6 / ESP32-P4 cartridge
#   PRG32_ARCHITECTURE=qemu ./build.sh  ESP32-C3 QEMU cartridge
#   SKIP_GENERATE=1 ./build.sh          reuse the generated sources
set -eu
PROJECT_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PRG32_ROOT=${PRG32_ROOT:-"$PROJECT_ROOT/../PRG32"}
PRG32_ROOT=$(CDPATH= cd -- "$PRG32_ROOT" && pwd)
ARCHITECTURE=${PRG32_ARCHITECTURE:-esp32c6}
case "$ARCHITECTURE" in
  esp32c6|qemu) ;;
  *) echo 'ERROR: PRG32_ARCHITECTURE must be esp32c6 or qemu' >&2; exit 2 ;;
esac
RAW="$PROJECT_ROOT/build/spacefall-$ARCHITECTURE-raw.prg32"
OUT=${OUT:-"$PROJECT_ROOT/build/spacefall-$ARCHITECTURE.prg32"}
cd "$PROJECT_ROOT"

# Use the ESP-IDF RISC-V toolchain from ~/.espressif when export.sh was not sourced.
if ! command -v riscv32-esp-elf-gcc >/dev/null 2>&1; then
  for bin in "$HOME"/.espressif/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin; do
    [ -x "$bin/riscv32-esp-elf-gcc" ] && PATH="$bin:$PATH"
  done
  export PATH
fi
mkdir -p build

if [ "${SKIP_GENERATE:-0}" != 1 ]; then
  python3 tools/generate_art.py
  python3 tools/compose_music.py
  python3 tools/generate_sfx.py
fi

# Strict host compile of the exact cartridge source.
"${CC:-cc}" -std=c99 -Wall -Wextra -Werror -ffreestanding -fsyntax-only -DSPACEFALL_HOST \
  -I "$PRG32_ROOT/components/prg32/include" \
  -I "$PRG32_ROOT/components/prg32_audio/include" src/game.c
python3 tools/check_relocations.py
python3 "$PRG32_ROOT/tools/prg32audio_pack.py" audio/audio.json --out build/audio.block

cd "$PRG32_ROOT"
python3 -m prg32 cartridge build \
  "$PROJECT_ROOT/src/game.c" \
  --portable \
  --architecture "$ARCHITECTURE" \
  --entry-prefix spacefall \
  --name "Space Fall" \
  --cart-ram-kib 128 \
  --multiplayer \
  --audio-block "$PROJECT_ROOT/build/audio.block" \
  --required-feature multiplayer \
  --required-feature audio_mod \
  --required-feature audio_buses \
  --required-feature audio_voices \
  --required-feature audio_handles \
  --required-feature saves \
  --required-feature sd_files \
  --out "$RAW"

# META (application id org.riscv-prg32.spacefall), ICON and COLO trailer.
python3 -m prg32 store attach-metadata "$RAW" \
  --out "$OUT" \
  --metadata "$PROJECT_ROOT/store/metadata.json" \
  --icon "$PROJECT_ROOT/store/icon-small.png" \
  --colophon "$PROJECT_ROOT/store/colophon.json" \
  --architecture "$ARCHITECTURE"
rm -f "$RAW"

size=$(wc -c < "$OUT")
limit=131072
printf 'cartridge: %s\nbytes: %s / %s (one 128 KiB flash slot)\n' "$OUT" "$size" "$limit"
[ "$size" -le "$limit" ] || { echo 'ERROR: the cartridge exceeds a 128 KiB PRG32 slot' >&2; exit 2; }
