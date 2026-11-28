#!/usr/bin/env python3
"""Differential test: lift a small AArch64 fixture and compare against a Python model.

This is the first gate for the emitter. It compiles the fixture with clang,
lifts every function, builds a native runner, and checks registers/memory.
"""
from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
BUILD = ROOT / "build" / "guest"
BUILD.mkdir(parents=True, exist_ok=True)

CC = "clang"
TARGET = ["--target=aarch64-linux-gnu", "-O1", "-ffreestanding", "-fno-stack-protector",
          "-fno-pic", "-fno-asynchronous-unwind-tables", "-fno-unwind-tables"]

RUNNER = r"""
#include "cpu.h"
#include "nx_ops.h"
#include <stdio.h>
#include <string.h>

typedef struct { const char *name; void (*f)(Ctx *); } Ent;

static uint64_t parse(const char *s) { return strtoull(s, 0, 0); }

int main(int argc, char **argv) {
  if (argc < 2) return 2;
  nx_mem_init(1 << 20);
  for (int k = 0; k < 0x20; k++) nx_mem[0x1000 + k] = (uint8_t)(0x10 + k);
  Ctx c;
  memset(&c, 0, sizeof c);
  for (int i = 2; i < argc && i - 2 < 8; i++) c.x[i - 2] = parse(argv[i]);
  for (size_t i = 0; i < sizeof(ents) / sizeof(ents[0]); i++) {
    if (!strcmp(ents[i].name, argv[1])) {
      ents[i].f(&c);
      printf("x0=%#llx x1=%#llx\n", (unsigned long long)c.x[0], (unsigned long long)c.x[1]);
      printf("mem=");
      for (int k = 0; k < 0x20; k++) printf("%02x", nx_mem[0x1000 + k]);
      printf("\n");
      return 0;
    }
  }
  fprintf(stderr, "no such function\n");
  return 3;
}
"""


def run(cmd, **kw):
    print("+", " ".join(str(c) for c in cmd))
    subprocess.run([str(c) for c in cmd], check=True, **kw)


def main() -> int:
    obj = BUILD / "arith.o"
    run([CC, *TARGET, "-c", ROOT / "tests/guest/arith.c", "-o", obj])

    lifted = BUILD / "arith_lift.c"
    manifest_path = BUILD / "arith_manifest.json"
    run([sys.executable, ROOT / "tools/lifter/lift_elf.py", obj, "--out", lifted, "--manifest", manifest_path])
    manifest = json.loads(manifest_path.read_text())
    by_name = {f["name"]: f["addr"] for f in manifest["functions"] if f["lifted"]}

    runner_c = BUILD / "runner.c"
    ents = "\n".join(f'  {{ "{n}", fn_t_{a:x} }},' for n, a in sorted(by_name.items()))
    decls = "\n".join(f"void fn_t_{a:x}(Ctx *);" for a in sorted(by_name.values()))
    runner_c.write_text(RUNNER.replace("static uint64_t parse", decls + "\nstatic uint64_t parse")
                        .replace("int main(", "static const Ent ents[] = {\n" + ents + "\n};\n\nint main("))

    runner = BUILD / "arith_runner"
    run([CC, "-O1", "-I", ROOT / "runtime/include", lifted, ROOT / "runtime/src/mem.c",
         ROOT / "tests/differential/host_support.c",
         runner_c, "-o", runner])

    def call(name, args):
        out = subprocess.run([str(runner), name, *[hex(a & 0xFFFFFFFFFFFFFFFF) for a in args]],
                             check=True, capture_output=True, text=True).stdout.strip().splitlines()
        regs = dict(x.split("=") for x in out[0].split())
        mem = bytes.fromhex(out[1].split("=")[1])
        return int(regs["x0"], 16), int(regs["x1"], 16), mem

    cases = []
    def check(name, args, want_x0, want_mem=None, signed32=False):
        x0, x1, mem = call(name, args)
        got = x0 & 0xFFFFFFFF if signed32 else x0
        want = (want_x0 & 0xFFFFFFFF) if signed32 else (want_x0 & 0xFFFFFFFFFFFFFFFF)
        ok = got == want
        if want_mem is not None:
            ok = ok and mem == want_mem
        cases.append((name, args, want_x0, got, mem.hex(), ok))
        if not ok:
            print(f"FAIL {name}{tuple(args)}: want {want_x0:#x} got {got:#x} mem={mem.hex()}")
        else:
            print(f"ok   {name}{tuple(args)} -> {got:#x}")

    check("add3", [1, 2, 3], 6)
    check("add3", [-1, 2, 5], 6)
    check("mulsub", [3, 4, 10], 10 - 3 * 4, signed32=True)
    check("mulsub", [7, 9, 3], 3 - 7 * 9, signed32=True)
    check("divu", [100, 7], 100 // 7)
    check("divu", [100, 0], 0)
    check("divs", [-7, 2], int(-7 / 2), signed32=True)
    check("divs", [7, -2], int(7 / -2), signed32=True)
    check("loop_sum", [10], sum(range(10)))
    check("loop_sum", [1000], sum(range(1000)))
    check("cond", [3, 7], 4)
    check("cond", [9, 2], 7)
    check("sel", [5, 2], 15)
    check("sel", [2, 5], 12)
    x = 0x12345678
    check("shift_mix", [x], (((x << 3) & 0xFFFFFFFF) ^ (x >> 5)) + (x & 0xFF) & 0xFFFFFFFF)
    x2 = 0xABCD12345678
    check("ubfx_test", [x2], (x2 >> 8) & 0xFFFF)
    check("bytes", [0x1000], 0x10 + 0x12 * 256)
    check("memtest", [0x1000, 42], 85,
          want_mem=bytes([42,0,0,0,0,0,0,0, 43,0,0,0,0,0,0,0]) + bytes(range(0x20, 0x30)))
    check("store32", [0x1000, 0x12345678], 0x1000,
          want_mem=bytes([0x10,0x11,0x12,0x13]) + (0x12345678 ^ 0xDEADBEEF).to_bytes(4, "little")
          + bytes(range(0x18, 0x30)))

    failed = [c for c in cases if not c[-1]]
    print(f"\n{len(cases) - len(failed)}/{len(cases)} passed")
    if failed:
        for c in failed:
            print(" FAILED", c[:3], "got", c[3], "mem", c[4])
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
