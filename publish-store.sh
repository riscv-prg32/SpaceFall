#!/bin/sh
# Build both cartridges, run the host tests, and write the Cartridge Store
# bundle dist/spacefall-store-<version>.zip, its .sha256, and dist/sdcard/,
# a folder to copy onto the root of a FAT32 microSD card.
set -eu
PROJECT_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$PROJECT_ROOT"
./tests/run.sh > build/host-tests.log || { cat build/host-tests.log; exit 1; }
tail -1 build/host-tests.log
python3 tools/make_store_art.py
PRG32_ARCHITECTURE=esp32c6 ./build.sh
PRG32_ARCHITECTURE=qemu SKIP_GENERATE=1 ./build.sh
set -- --esp32c6 build/spacefall-esp32c6.prg32 --qemu build/spacefall-qemu.prg32
if [ -n "${VERSION:-}" ]; then set -- "$@" --version "$VERSION"; fi
python3 tools/make_store_bundle.py "$@"
cp build/spacefall-esp32c6.prg32 dist/spacefall-esp32c6.prg32
cp build/spacefall-qemu.prg32 dist/spacefall-qemu.prg32
rm -rf dist/sdcard
mkdir -p dist/sdcard/PRG32/CARTS dist/sdcard/PRG32/DATA/org.riscv-prg32.spacefall
cp build/spacefall-esp32c6.prg32 dist/sdcard/PRG32/CARTS/spacefall.prg32
cp store/sdcard/HISCORE.TXT dist/sdcard/PRG32/DATA/org.riscv-prg32.spacefall/HISCORE.TXT
(cd dist && shasum -a 256 spacefall-esp32c6.prg32 spacefall-qemu.prg32 sdcard/PRG32/CARTS/spacefall.prg32 > cartridges.sha256)
echo "dist/: store bundle, cartridges and sdcard/ ready"
