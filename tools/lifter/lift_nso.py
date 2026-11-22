#!/usr/bin/env python3
"""Lift a BOTW NSO module to C (all or a prefix of its eh_frame functions)."""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools" / "lifter"))

from emit import lift_module, lift_extras  # noqa: E402
from nso import add_call_targets, func_starts, jump_table_targets, load, pointer_targets  # noqa: E402
import tables  # noqa: E402

BASE = {"main": 0x01000000, "sdk": 0x04000000, "subsdk0": 0x05000000}
PROBES_PATH = ROOT / "tools" / "lifter" / "probes.json"


def load_probes(module: str, base: int) -> dict[int, list[dict]]:
    """Diagnostic probes from tools/lifter/probes.json, keyed by image offset.

    Each entry is {va, fmt, args?, limit?, if?}; `va` is the runtime address the
    disassembly shows (module base + offset), exactly as it appears in a fault
    or trace line. Keeping probes here means they survive every relift of the
    generated C tree, which is otherwise disposable.
    """
    if not PROBES_PATH.exists():
        return {}
    try:
        doc = json.loads(PROBES_PATH.read_text())
    except Exception as exc:
        print(f"warning: probes.json unreadable ({exc})", file=sys.stderr)
        return {}
    out: dict[int, list[dict]] = {}
    for pr in doc.get(module, []):
        va = int(str(pr["va"]), 0)
        off = va - base
        if not (0 <= off < 0x10000000):
            print(f"warning: probe va {va:#x} outside {module}", file=sys.stderr)
            continue
        out.setdefault(off, []).append(pr)
    return out


def reloc_extras(data: Path, module: str, text_end: int, starts: list[int]) -> list[int]:
    """Code pointers from the verified relocation tables (empty if unavailable)."""
    tab = data / "native-reference" / "build-game-data-botw160" / "runtime-tables.bin"
    if not tab.exists():
        return []
    try:
        mods = tables.load(str(tab))
    except Exception as exc:  # tables are optional for lifting
        print(f"warning: relocation tables unavailable ({exc})", file=sys.stderr)
        return []
    return pointer_targets(module, mods, text_end, starts)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", type=Path, default=ROOT / "data" / "botw160")
    ap.add_argument("--module", default="main")
    ap.add_argument("--out", type=Path)
    ap.add_argument("--manifest", type=Path)
    ap.add_argument("--limit", type=int)
    ap.add_argument("--function", type=lambda s: int(s, 0))
    ap.add_argument("--base", type=lambda s: int(s, 0))
    ap.add_argument("--out-dir", type=Path)
    ap.add_argument("--chunk-size", type=int, default=1000)
    args = ap.parse_args()

    n = load(str(args.data / "exefs" / args.module))
    starts, _ = add_call_targets(n.image, n.text_end, func_starts(n.image, n.text_end))
    extras = reloc_extras(args.data, args.module, n.text_end, starts)
    jt = jump_table_targets(n.image, starts, n.text_end)
    print(f"{args.module}: {len(jt)} jump-table targets", file=sys.stderr)
    base = args.base if args.base is not None else BASE[args.module]
    probes = load_probes(args.module, base)
    if probes:
        print(f"{args.module}: {sum(len(v) for v in probes.values())} probes", file=sys.stderr)
    if args.out_dir:
        args.out_dir.mkdir(parents=True, exist_ok=True)
        all_lifted = []
        parts = []
        idx = 0
        part_no = 0
        while idx < len(starts) and (args.limit is None or len(all_lifted) < args.limit):
            count = args.chunk_size
            if args.limit is not None:
                count = min(count, args.limit - len(all_lifted))
            before = idx
            body, lifted, nxt = lift_module(args.module, base, n.image, starts, n.text_end,
                                            start_index=idx, max_primary=count, jump_targets=jt,
                                            probes=probes)
            if not lifted:
                break
            part = args.out_dir / f"part_{part_no:04d}.c"
            part.write_text('#include "cpu.h"\n#include "nx_ops.h"\n\n' + body)
            parts.append(str(part))
            all_lifted.extend(lifted)
            idx = nxt
            part_no += 1
            if idx <= before:
                break
        # Extra entry copies only for interior code pointers the primary/blocks
        # do not already cover (a function pointer must enter a lifted function).
        lifted_set = set(all_lifted)
        extras = [t for t in extras if t not in lifted_set]
        extra_names: list[int] = []
        if extras:
            ebody, elifted = lift_extras(args.module, base, n.image, starts, n.text_end, extras, jt,
                                         probes)
            if elifted:
                epart = args.out_dir / "extras.c"
                epart.write_text('#include "cpu.h"\n#include "nx_ops.h"\n\n' + ebody)
                parts.append(str(epart))
                all_lifted.extend(elifted)
                extra_names = elifted
        manifest = {"module": args.module, "base": base, "text_end": n.text_end,
                    "extras": extra_names,
                    "functions_total": len(starts) + len(extras), "functions_lifted": len(all_lifted),
                    "functions": all_lifted, "parts": parts}
        mpath = args.manifest or (args.out_dir / "manifest.json")
        mpath.write_text(json.dumps(manifest, indent=2) + "\n")
        print(json.dumps({k: v for k, v in manifest.items() if k != "functions" and k != "parts"}, indent=2))
        print(f"{len(parts)} parts -> {args.out_dir}")
        return 0
    if not args.out:
        raise SystemExit("--out is required unless --out-dir is used")
    body, lifted, _ = lift_module(args.module, base, n.image, starts, n.text_end,
                               limit=args.limit, only=args.function, jump_targets=jt,
                               probes=probes)
    # NOTE: the single-file debug path emits fn_<module>_ names only; extra entry
    # copies (fn_<module>x_) are generated by the --out-dir build path. Keeping
    # extras out here avoids declaring a dispatch entry with no definition.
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
