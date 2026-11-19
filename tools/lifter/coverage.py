#!/usr/bin/env python3
"""Instruction coverage report for a BOTW module (what the lifter can emit)."""
from __future__ import annotations

import argparse
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools" / "lifter"))

from emit import Emitter, Function  # noqa: E402
from nso import load  # noqa: E402


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--module", default="main")
    ap.add_argument("--sample-mb", type=float, default=8.0)
    args = ap.parse_args()
    img = ROOT / "data" / "botw160" / "exefs" / args.module
    n = load(str(img))
    em = Emitter(args.module, 0, n.image, set(), n.text_end)
    end = min(n.text_end, int(args.sample_mb * 1024 * 1024))
    total = 0
    ok = 0
    bad = Counter()
    bad_examples = {}
    for ins in em.md.disasm(n.image[:end], 0):
        total += 1
        mn = ins.mnemonic
        em.out.clear()
        em.indent = 1
        em.cur_pc = -1
        try:
            em._emit(ins, mn, ins.operands)
            ok += 1
        except NotImplementedError:
            bad[mn] += 1
            bad_examples.setdefault(mn, f"{ins.address:#x}: {ins.mnemonic} {ins.op_str}")
        except Exception as e:  # emitter bug: count separately but do not crash the survey
            bad[f"!{mn}:{type(e).__name__}"] += 1
            bad_examples.setdefault(f"!{mn}", f"{ins.address:#x}: {ins.mnemonic} {ins.op_str} ({e})")
    print(f"{args.module}: {total} instructions in first {end/1048576:.1f} MiB")
    print(f"supported: {ok} ({100.0*ok/total:.2f}%)  unsupported: {total-ok} ({100.0*(total-ok)/total:.2f}%)")
    print("\ntop unsupported mnemonics:")
    for mn, cnt in bad.most_common(40):
        print(f"  {mn:16s} {cnt:9d}  ({100.0*cnt/total:5.2f}%)  e.g. {bad_examples.get(mn,'')}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
