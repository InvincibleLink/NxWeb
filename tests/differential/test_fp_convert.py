#!/usr/bin/env python3
"""Compare lifted scalar conversion result bits with Unicorn's AArch64 CPU."""
import math
import random
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from harness import Harness, ROOT
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn.arm64_const import UC_ARM64_REG_X0, UC_ARM64_REG_X30, UC_ARM64_REG_Q0


def main():
    h = Harness(ROOT / 'tests/guest/fp_convert.S', 'fp_convert')
    with h.obj.open('rb') as stream:
        elf = ELFFile(stream)
        code = elf.get_section_by_name('.text').data()
        symbols = {s.name: s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()
                   if s['st_info']['type'] == 'STT_FUNC'}
    rng = random.Random(20261129)
    integers = [0, 1, 720, 1280, 0x7fffffff, 0x80000000, 0xffffffff,
                0x7fffffffffffffff, 0x8000000000000000, 0xffffffffffffffff]
    integers += [rng.getrandbits(64) for _ in range(16)]
    floats = [0., -0., 1.5, 2.5, -1.5, -2.5, 720., 1280.,
              math.inf, -math.inf, math.nan, 2.**31, -2.**31,
              2.**32, 2.**63, -2.**63, 2.**64]
    floats += [rng.uniform(-1e7, 1e7) for _ in range(16)]
    cases = []
    base, stop = 0x100000, 0x10ff00
    for name in sorted(symbols):
        width = 's' if name.startswith(('s_', 'gp_s_')) else 'd'
        inputs = integers if 'cvtf' in name else [
            int.from_bytes(struct.pack('<f' if width == 's' else '<d', v), 'little') for v in floats]
        for raw in inputs:
            uc = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
            uc.mem_map(base, 0x10000); uc.mem_write(base, code)
            uc.reg_write(UC_ARM64_REG_X0, raw); uc.reg_write(UC_ARM64_REG_X30, stop)
            uc.emu_start(base + symbols[name], stop, count=20)
            expected_x = uc.reg_read(UC_ARM64_REG_X0)
            expected_v = uc.reg_read(UC_ARM64_REG_Q0)
            r = h.call(name, [raw])
            actual_v = r.v0d | r.v0hi << 64
            ok = r.x0 == expected_x and actual_v == expected_v
            cases.append((ok, f'{name}({raw:#x}) x0={r.x0:#x}/{expected_x:#x} '
                              f'v0={actual_v:#x}/{expected_v:#x}'))
    # Keep successful evidence compact; report every failure.
    failed = [case for case in cases if not case[0]]
    for _, message in failed:
        print('FAIL', message)
    print(f'{len(cases)-len(failed)}/{len(cases)} Unicorn scalar conversion cases passed')
    return bool(failed)


if __name__ == '__main__':
    raise SystemExit(main())
