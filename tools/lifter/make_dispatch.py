#!/usr/bin/env python3
"""Combine lifted module manifests into one guest-PC dispatch table."""
from __future__ import annotations

import argparse
import json
from pathlib import Path


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--manifest", type=Path, action="append", required=True)
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()

    entries = [
        (0x08000000, "nx_cb_ready"),
        (0x08000010, "nx_cb_inits"),
        (0x08000020, "nx_cb_finis"),
    ]
    by_mod = {}
    for mp in args.manifest:
        man = json.loads(mp.read_text())
        mod, base = man["module"], man["base"]
        extras = set(man.get("extras", []))
        by_mod[mod] = {"base": base, "count": len(man["functions"]), "extras": len(extras)}
        for off in man["functions"]:
            name = f"fn_{mod}x_{off:x}" if off in extras else f"fn_{mod}_{off:x}"
            entries.append((base + off, name))
    entries.sort()

    lines = ['#include "cpu.h"', '#include "loader.h"', '#include <stdio.h>', ""]
    for mod, info in by_mod.items():
        lines.append(f"/* {mod}: {info['count']} functions at base {info['base']:#x} */")
    for _, name in entries:
        lines.append(f"void {name}(Ctx *c);")
    lines += [
        "void nx_cb_ready(Ctx *c);",
        "void nx_cb_inits(Ctx *c);",
        "void nx_cb_finis(Ctx *c);",
        "void nx_hle_unresolved(Ctx *c, uint64_t addr);",
        "",
        "typedef struct { uint64_t a; void (*f)(Ctx *); } NxEnt;",
        "static const NxEnt nx_ents[] = {",
        "  { 0x08000000ull, nx_cb_ready },",
        "  { 0x08000010ull, nx_cb_inits },",
        "  { 0x08000020ull, nx_cb_finis },",
    ]
    for addr, name in entries:
        lines.append(f"  {{ {addr:#x}ull, {name} }},")
    lines += [
        "};",
        "",
        "static int nx_nnmain_logged;",
        "extern Ctx *nx_cur_ctx;",
        "int nx_override(Ctx *c, uint64_t a);",
        "void nx_dispatch(Ctx *c) {",
        "  uint64_t a = c->nx_next;",
        "  if (!a) {",
        '    fprintf(stderr, "[nx] null indirect call at pc=%#llx x0=%#llx x1=%#llx lr=%#llx\\n",',
        "            (unsigned long long)c->pc, (unsigned long long)c->x[0],",
        "            (unsigned long long)c->x[1], (unsigned long long)c->x[30]);",
        "    { uint64_t fp = c->x[29];",
        "      for (int i = 0; i < 10 && fp && fp + 16 <= nx_mem_size; i++) {",
        "        uint64_t prev, ret;",
        "        memcpy(&prev, nx_mem + fp, 8); memcpy(&ret, nx_mem + fp + 8, 8);",
        '        fprintf(stderr, "[nx]   frame[%d] fp=%#llx ret=%#llx\\n", i, (unsigned long long)fp, (unsigned long long)ret);',
        "        if (prev <= fp) break;",
        "        fp = prev;",
        "      } }",
        "    abort();",
        "  }",
        "  nx_cur_ctx = c;",
        "  if (nx_override(c, a)) return;",
        "  if (a == 0x01e53710ull && !nx_nnmain_logged) { nx_nnmain_logged = 1;",
        '    fprintf(stderr, "[boot] nnMain reached (guest pc=%#llx)\\n", (unsigned long long)c->pc); }',
        "  size_t lo = 0, hi = sizeof(nx_ents) / sizeof(nx_ents[0]);",
        "  while (lo < hi) {",
        "    size_t m = (lo + hi) / 2;",
        "    if (nx_ents[m].a < a) lo = m + 1;",
        "    else if (nx_ents[m].a > a) hi = m;",
        "    else { __attribute__((musttail)) return nx_ents[m].f(c); }",
        "  }",
        "  if (a >= NX_STUB_BASE && a < NX_STUB_BASE + 512 * NX_STUB_STRIDE) {",
        "    nx_hle_unresolved(c, a); return;",
        "  }",
        '  nx_fault(a, 0, c->pc, "unlifted target");',
        "}",
    ]
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text("\n".join(lines) + "\n")
    print(json.dumps({"entries": len(entries), "modules": by_mod, "out": str(args.out)}, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
