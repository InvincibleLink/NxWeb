#!/usr/bin/env python3
"""Lift a BOTW NSO module to C (all or a prefix of its eh_frame functions)."""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools" / "lifter"))

from emit import lift_module  # noqa: E402
from nso import func_starts, load  # noqa: E402

BASE = {"main": 0x01000000, "sdk": 0x04000000, "subsdk0": 0x05000000}


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", type=Path, default=ROOT / "data" / "botw160")
    ap.add_argument("--module", default="main")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--manifest", type=Path)
    ap.add_argument("--limit", type=int)
    ap.add_argument("--function", type=lambda s: int(s, 0))
    ap.add_argument("--base", type=lambda s: int(s, 0))
    args = ap.parse_args()

    n = load(str(args.data / "exefs" / args.module))
    starts = func_starts(n.image, n.text_end)
    base = args.base if args.base is not None else BASE[args.module]
    body, lifted = lift_module(args.module, base, n.image, starts, n.text_end,
                               limit=args.limit, only=args.function)
    out = []
    out.append('#include "cpu.h"')
    out.append('#include "nx_ops.h"')
    out.append("")
    for st in lifted:
        out.append(f"void fn_{args.module}_{st:x}(Ctx *c);")
    out.append("")
    out.append(body)
    out.append("")
    out.append("typedef struct { uint64_t a; void (*f)(Ctx *); } NxEnt;")
    out.append("static const NxEnt nx_ents[] = {")
    for st in lifted:
        out.append(f"  {{ {base + st:#x}ull, fn_{args.module}_{st:x} }},")
    out.append("};")
    out.append("")
    out.append("void nx_dispatch(Ctx *c, uint64_t a) {")
    out.append("  size_t lo = 0, hi = sizeof(nx_ents) / sizeof(nx_ents[0]);")
    out.append("  while (lo < hi) { size_t m = (lo + hi) / 2;")
    out.append("    if (nx_ents[m].a < a) lo = m + 1; else if (nx_ents[m].a > a) hi = m;")
    out.append("    else { nx_ents[m].f(c); return; } }")
    out.append('  nx_fault(a, 0, c->pc, "unlifted target");')
    out.append("}")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text("\n".join(out) + "\n")
    manifest = {
        "module": args.module,
        "base": base,
        "text_end": n.text_end,
        "functions_total": len(starts),
        "functions_lifted": len(lifted),
        "out": str(args.out),
    }
    if args.manifest:
        args.manifest.write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
