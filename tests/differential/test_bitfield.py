#!/usr/bin/env python3
"""Compare bitfield insert result bits with Unicorn, including FP mantissas."""
import random
import struct
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from harness import Harness, ROOT
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn.arm64_const import UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X30


def main():
    h = Harness(ROOT / 'tests/guest/bitfield.S', 'bitfield')
    with h.obj.open('rb') as stream:
        elf = ELFFile(stream)
        code = elf.get_section_by_name('.text').data()
        symbols = {s.name: s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()
                   if s['st_info']['type'] == 'STT_FUNC'}
    rng = random.Random(20261129)
    values = [0, 1, 0xffffffff, 0xffffffffffffffff, 0x8000000080000000,
              0xaaaaaaaa55555555, 0x123456789abcdef0]
    pairs = [(a, b) for a in values for b in values]
    pairs += [(rng.getrandbits(64), rng.getrandbits(64)) for _ in range(12)]
    base, stop = 0x100000, 0x10ff00
    failures, count = [], 0
    for name in sorted(symbols):
        for a, b in pairs:
            uc = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
            uc.mem_map(base, 0x10000); uc.mem_write(base, code)
            uc.reg_write(UC_ARM64_REG_X0, a); uc.reg_write(UC_ARM64_REG_X1, b)
            uc.reg_write(UC_ARM64_REG_X30, stop)
            uc.emu_start(base + symbols[name], stop, count=20)
            expected = (uc.reg_read(UC_ARM64_REG_X0), uc.reg_read(UC_ARM64_REG_X1))
            actual = h.call(name, [a, b])
            count += 1
            ok = (actual.x0, actual.x1) == expected
            if name == 'random_float_bits':
                value = struct.unpack('<f', expected[0].to_bytes(4, 'little'))[0]
                assert 0 <= value < 1, value
            if not ok:
                failures.append(f'{name}({a:#x},{b:#x}) '
                                f'actual=({actual.x0:#x},{actual.x1:#x}) expected={expected}')
    for message in failures[:12]:
        print('FAIL', message)
    print(f'{count-len(failures)}/{count} Unicorn bitfield cases passed; failures={len(failures)}')
    return bool(failures)


if __name__ == '__main__':
    raise SystemExit(main())
