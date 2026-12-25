#!/usr/bin/env python3
"""Fail if the cartridge object holds absolute R_RISCV_32 relocations.

A portable PRG32 package is loaded at a host-dependent address and carries no
relocation records, so a pointer stored in initialized data (or a jump table)
would point at the link-time address. Native host builds cannot see this; the
object is compiled here with the flags of `prg32 cartridge build --portable`.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
FRAMEWORK = Path(os.environ.get('PRG32_ROOT', ROOT.parent / 'PRG32')).resolve()
FLAGS = ['-mcmodel=medany', '-msmall-data-limit=0', '-fno-jump-tables', '-fno-tree-switch-conversion',
         '-std=c99', '-ffreestanding', '-fno-builtin', '-Os', '-march=rv32imc_zicsr_zifencei', '-mabi=ilp32']


def main():
    with tempfile.TemporaryDirectory(prefix='spacefall-reloc-') as temporary:
        obj = Path(temporary) / 'game.o'
        subprocess.run(['riscv32-esp-elf-gcc', *FLAGS,
                        '-I', str(FRAMEWORK / 'components/prg32/include'),
                        '-I', str(FRAMEWORK / 'components/prg32_audio/include'),
                        '-c', str(ROOT / 'src/game.c'), '-o', str(obj)], check=True)
        table = subprocess.run(['riscv32-esp-elf-objdump', '-r', str(obj)],
                               check=True, capture_output=True, text=True).stdout
        undefined = subprocess.run(['riscv32-esp-elf-nm', '-u', str(obj)],
                                   check=True, capture_output=True, text=True).stdout.split()
    absolute = [line for line in table.splitlines() if line.split()[1:2] == ['R_RISCV_32']]
    if absolute:
        print('absolute R_RISCV_32 relocations found:', *absolute[:10], sep='\n  ')
        sys.exit(1)
    libc = [name for name in undefined if name not in ('U',) and not name.startswith('prg32_')]
    if libc:
        print('undefined non-ABI symbols (the cartridge links with -nostdlib):', *libc, sep='\n  ')
        sys.exit(1)
    print('portable relocation check: PASS (no R_RISCV_32, only prg32_* imports)')


if __name__ == '__main__':
    main()
