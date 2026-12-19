#!/usr/bin/env python3
"""Element-indexed vector move and single-lane struct load/store differential test."""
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
          "-fno-pic", "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
          "-fno-math-errno"]

RUNNER = r"""
#include "cpu.h"
#include "nx_ops.h"
#include <stdio.h>
#include <string.h>
@DECLS@
typedef struct { const char *name; void (*f)(Ctx *); } Ent;
static const Ent ents[] = {
@ENTS@
};
int main(int argc, char **argv) {
  if (argc < 3) return 2;
  nx_mem_init(1 << 20);
  for (int k = 0; k < 0x20; k++) nx_mem[0x1000 + k] = (uint8_t)(0x10 + k);
  Ctx c;
  memset(&c, 0, sizeof c);
  c.x[0] = strtoull(argv[2], 0, 0);
  for (size_t i = 0; i < sizeof(ents) / sizeof(ents[0]); i++)
    if (!strcmp(ents[i].name, argv[1])) { ents[i].f(&c); break; }
  printf("mem=");
  for (int k = 0; k < 0x20; k++) printf("%02x", nx_mem[0x1000 + k]);
  printf("\n");
  return 0;
}
"""


def run(cmd):
    print("+", " ".join(str(c) for c in cmd))
    subprocess.run([str(c) for c in cmd], check=True, timeout=120)


def main() -> int:
    obj = BUILD / "simd_lane.o"
    lifted = BUILD / "simd_lane_lift.c"
    manifest_path = BUILD / "simd_lane_manifest.json"
    runner_c = BUILD / "simd_lane_runner.c"
    runner = BUILD / "simd_lane_runner"
    run([CC, *TARGET, "-c", ROOT / "tests/guest/simd_lane.c", "-o", obj])
    run([sys.executable, ROOT / "tools/lifter/lift_elf.py", obj,
         "--out", lifted, "--manifest", manifest_path])
    manifest = json.loads(manifest_path.read_text())
    by_name = {f["name"]: f["addr"] for f in manifest["functions"] if f["lifted"]}
    decls = "\n".join(f"void fn_t_{a:x}(Ctx *);" for a in sorted(by_name.values()))
    ents = "\n".join(f'  {{ "{n}", fn_t_{a:x} }},' for n, a in sorted(by_name.items()))
    runner_c.write_text(RUNNER.replace("@DECLS@", decls).replace("@ENTS@", ents))
    run([CC, "-O1", "-I", ROOT / "runtime/include", lifted,
         ROOT / "runtime/src/mem.c", ROOT / "tests/differential/host_support.c",
         runner_c, "-o", runner])
    tail = bytes(range(0x20, 0x30))
    # ld4 over the 0x10..0x1f words: v4={10,14}, v5={11,15}, v6={12,16},
    # v7={13,17}; st1 writes {10, 0x15} then {0x12, 0x17}.
    cases = [
        ("extract_short", "16172021222324250000000000000000"),
        ("immediate_lanes", "ffff2d00ffff2d000081008100810081"),
        ("zip_self", "10111213101112131415161714151617"),
        ("reverse_words", "14151617101112130000000000000000"),
        ("sum_self", "00000040000000400000000000000000"),
        ("widen_bounds", "10110000121300001415000016170000"),
        ("widen_signed", "cecdffffcac9ffffc6c5ffffc2c1ffff"),
        # Indices 6..0 reverse the low bytes, then 255 misses the table.
        ("tbl_short", "16151413121110000000000000000000"),
        ("tbl_pair", "27262524232221201f1e1d1c1b1a1918"),
        ("shift_lanes", "02030303c0c0c04000000000ffffffff"),
        ("mov_lane", "0000000018191a1b0000000014151617"),
        ("ld1_lane", "101112131011121318191a1b1c1d1e1f"),
        ("ld4_lane", "18191a1b2c2d2e2f18191a1b1c1d1e1f"),
    ]
    failed = 0
    for name, want_hex in cases:
        out = subprocess.run([str(runner), name, "0x1000"], check=True,
                             capture_output=True, text=True)
        mem = bytes.fromhex(out.stdout.strip().split("=")[1])
        ok = mem == bytes.fromhex(want_hex) + tail
        print(("ok   " if ok else "FAIL ") + name + " -> " + mem.hex())
        failed += 0 if ok else 1
    print(f"\n{len(cases) - failed}/{len(cases)} passed")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
