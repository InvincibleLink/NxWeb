"""Shared harness: compile an AArch64 fixture, lift it, build a native runner."""
from __future__ import annotations

import json
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
BUILD = ROOT / "build" / "guest"

CC = "clang"
TARGET = ["--target=aarch64-linux-gnu", "-O1", "-ffreestanding", "-fno-stack-protector",
          "-fno-pic", "-fno-asynchronous-unwind-tables", "-fno-unwind-tables", "-fno-math-errno"]

RUNNER = r"""
#include "cpu.h"
#include "nx_ops.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

@DECLS@

typedef struct { const char *name; void (*f)(Ctx *); } Ent;
static const Ent ents[] = {
@ENTS@
};

int main(int argc, char **argv) {
  if (argc < 2) return 2;
  nx_mem_init(1 << 20);
  for (int k = 0; k < 0x20; k++) nx_mem[0x1000 + k] = (uint8_t)(0x10 + k);
  Ctx c;
  memset(&c, 0, sizeof c);
  int gp = 0, fp = 0;
  for (int i = 2; i < argc; i++) {
    const char *a = argv[i];
    if (a[0] == 's' && gp < 99) {
      c.v[fp].fs[0] = strtof(a + 1, 0); fp++;
    } else if (a[0] == 'd') {
      c.v[fp].fd[0] = strtod(a + 1, 0); fp++;
    } else if (a[0] == 'x' || a[0] == 'v') {
      c.v[fp].fd[0] = (double)strtoull(a + 1, 0, 0); fp++;
    } else {
      c.x[gp++] = strtoull(a, 0, 0);
    }
  }
  for (size_t i = 0; i < sizeof(ents) / sizeof(ents[0]); i++) {
    if (!strcmp(ents[i].name, argv[1])) {
      ents[i].f(&c);
      uint32_t s0; uint64_t d0;
      memcpy(&s0, &c.v[0].fs[0], 4);
      memcpy(&d0, &c.v[0].fd[0], 8);
      printf("x0=%#llx x1=%#llx v0s=%#x v0d=%#llx v0hi=%#llx\n",
             (unsigned long long)c.x[0], (unsigned long long)c.x[1],
             s0, (unsigned long long)d0, (unsigned long long)c.v[0].d[1]);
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


@dataclass
class CaseResult:
    name: str
    args: list
    x0: int
    x1: int
    v0s: int
    v0d: int
    mem: bytes
    v0hi: int = 0


class Harness:
    def __init__(self, fixture: Path, name: str):
        BUILD.mkdir(parents=True, exist_ok=True)
        self.obj = BUILD / f"{name}.o"
        self.lifted = BUILD / f"{name}_lift.c"
        self.manifest = BUILD / f"{name}_manifest.json"
        self.runner = BUILD / f"{name}_runner"
        self.name = name
        self._run([CC, *TARGET, "-c", fixture, "-o", self.obj])
        self._run([sys.executable, ROOT / "tools/lifter/lift_elf.py", self.obj,
                   "--out", self.lifted, "--manifest", self.manifest])
        man = json.loads(self.manifest.read_text())
        self.by_name = {f["name"]: f["addr"] for f in man["functions"] if f["lifted"]}
        decls = "\n".join(f"void fn_t_{a:x}(Ctx *);" for a in sorted(self.by_name.values()))
        ents = "\n".join(f'  {{ "{n}", fn_t_{a:x} }},' for n, a in sorted(self.by_name.items()))
        src = RUNNER.replace("@DECLS@", decls).replace("@ENTS@", ents)
        runner_c = BUILD / f"{name}_runner.c"
        runner_c.write_text(src)
        self._run([CC, "-O1", "-I", ROOT / "runtime/include", self.lifted,
                   ROOT / "runtime/src/mem.c", ROOT / "tests/differential/host_support.c",
                   runner_c, "-o", self.runner])

    @staticmethod
    def _run(cmd):
        print("+", " ".join(str(c) for c in cmd))
        subprocess.run([str(c) for c in cmd], check=True, timeout=120)

    def call(self, fn: str, args: list) -> CaseResult:
        argv = [str(self.runner), fn]
        for a in args:
            if isinstance(a, str):
                argv.append(a)
            elif isinstance(a, float):
                argv.append("d" + repr(a))
            else:
                argv.append(hex(a & 0xFFFFFFFFFFFFFFFF))
        out = subprocess.run(argv, check=True, capture_output=True, text=True, timeout=10).stdout.strip().splitlines()
        regs = dict(x.split("=") for x in out[0].split())
        mem = bytes.fromhex(out[1].split("=")[1])
        return CaseResult(fn, args, int(regs["x0"], 16), int(regs["x1"], 16),
                          int(regs["v0s"], 16), int(regs["v0d"], 16), mem,
                          int(regs["v0hi"], 16))

    def report(self, cases: list[tuple[bool, str]]):
        failed = [c for c in cases if not c[0]]
        for ok, msg in cases:
            print(("ok   " if ok else "FAIL ") + msg)
        print(f"\n{len(cases) - len(failed)}/{len(cases)} passed")
        return 1 if failed else 0
