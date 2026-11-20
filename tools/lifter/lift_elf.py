#!/usr/bin/env python3
"""Lift a standalone AArch64 relocatable ELF (test fixtures)."""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from elftools.elf.elffile import ELFFile

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools" / "lifter"))

from emit import lift_module  # noqa: E402


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("elf", type=Path)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--manifest", type=Path)
    ap.add_argument("--function", type=lambda s: int(s, 0))
    args = ap.parse_args()

    with args.elf.open("rb") as f:
        elf = ELFFile(f)
        text = elf.get_section_by_name(".text")
        if text is None:
            raise SystemExit("no .text")
        image = text.data()
        text_off = text["sh_offset"]
        symtab = elf.get_section_by_name(".symtab")
        funcs = []
        if symtab:
            for s in symtab.iter_symbols():
                if s["st_info"]["type"] == "STT_FUNC" and s["st_size"]:
                    funcs.append((s["st_value"], s.name, s["st_size"]))
    funcs.sort()
    starts = [a for a, _, _ in funcs] or [0]
    if starts[0] != 0:
        starts = [0] + starts
    starts = sorted(set(starts))
    names = {a: n for a, n, _ in funcs}

    body, lifted, _ = lift_module("t", 0, image, starts, len(image),
                               only=args.function)
    out = []
    out.append('#include "cpu.h"')
    out.append('#include "nx_ops.h"')
    out.append("")
    for st in lifted:
        out.append(f"void fn_t_{st:x}(Ctx *c);")
    out.append("")
    out.append(body)
    out.append("")
    out.append("typedef struct { uint64_t a; void (*f)(Ctx *); } NxEnt;")
    out.append("static const NxEnt nx_ents[] = {")
    for st in lifted:
        out.append(f"  {{ {st:#x}ull, fn_t_{st:x} }},")
    out.append("};")
    out.append("")
    out.append("void nx_dispatch(Ctx *c) {")
    out.append("  uint64_t a = c->nx_next;")
    out.append("  size_t lo = 0, hi = sizeof(nx_ents) / sizeof(nx_ents[0]);")
    out.append("  while (lo < hi) { size_t m = (lo + hi) / 2;")
    out.append("    if (nx_ents[m].a < a) lo = m + 1; else if (nx_ents[m].a > a) hi = m;")
    out.append("    else { nx_ents[m].f(c); return; } }")
    out.append('  nx_fault(a, 0, c->pc, "unlifted target");')
    out.append("}")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text("\n".join(out) + "\n")

    manifest = {
        "elf": str(args.elf),
        "text_offset": text_off,
        "text_size": len(image),
        "functions": [{"addr": a, "name": names.get(a, ""), "lifted": a in lifted} for a, _, _ in funcs],
    }
    if args.manifest:
        args.manifest.write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
