#!/usr/bin/env python3
"""Model the guest module layout, relocations and imports (no execution).

Uses the verified TOTKTAB1 tables (symbols/relocations) and the NSO images.
Produces build/loader-model.json: bases, entry, resolved/unresolved imports.
"""
from __future__ import annotations

import argparse
import json
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools" / "lifter"))

import tables  # noqa: E402
from nso import load  # noqa: E402

BASES = {"main": 0x01000000, "sdk": 0x04000000, "subsdk0": 0x05000000}
ENTRY = "_ZN2nn4init5StartEmmPFvvES2_"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", type=Path, default=ROOT / "data" / "botw160")
    ap.add_argument("--out", type=Path, default=ROOT / "build" / "loader-model.json")
    args = ap.parse_args()

    tab_path = args.data / "native-reference" / "build-game-data-botw160" / "runtime-tables.bin"
    mods = tables.load(str(tab_path))
    images = {name: load(str(args.data / "exefs" / name)) for name in BASES}

    defined = {}
    for name, m in mods.items():
        for s in m.symbols:
            if s.defined:
                defined.setdefault(s.name, (name, s.value))

    report = {"modules": {}, "unresolved": Counter(), "cross": Counter(), "entry": None}
    for name, m in mods.items():
        base = BASES[name]
        img = images[name]
        unresolved = []
        cross = []
        ok = 0
        for r in m.relocs:
            if r.kind == 1027:  # R_AARCH64_RELATIVE
                ok += 1
                continue
            if r.symbol >= len(m.symbols):
                unresolved.append(f"bad-symbol-index:{r.symbol}")
                continue
            s = m.symbols[r.symbol]
            if s.defined:
                ok += 1
            elif s.name in defined:
                cross.append(s.name)
                ok += 1
            else:
                unresolved.append(s.name)
        report["modules"][name] = {
            "base": base,
            "image_size": len(img.image),
            "text_end": img.text_end,
            "symbols": len(m.symbols),
            "relocations": len(m.relocs),
            "resolved_or_relative": ok,
            "unresolved_count": len(unresolved),
            "cross_module_count": len(cross),
            "unresolved_unique": len(set(unresolved)),
        }
        report["unresolved"].update(unresolved)
        report["cross"].update(cross)
        entry = next((s for s in m.symbols if s.name == ENTRY), None)
        if entry:
            report["entry"] = {"module": name, "offset": entry.value, "address": base + entry.value}
    report["unresolved"] = dict(report["unresolved"].most_common(60))
    report["cross"] = dict(report["cross"].most_common(30))
    report["unresolved_total"] = sum(report["unresolved"].values())
    report["cross_total"] = sum(report["cross"].values())
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps({k: v for k, v in report.items() if k not in ("unresolved", "cross")}, indent=2))
    print("\ntop unresolved imports:")
    for k, v in list(report["unresolved"].items())[:40]:
        print(f"  {v:8d}  {k}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
