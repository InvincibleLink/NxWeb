#!/usr/bin/env python3
"""Print the module model the lifter will use: segments, entry, symbols, imports.

Run: .venv/bin/python tools/inspect_modules.py [--data data/botw160]
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

from elftools.elf.elffile import ELFFile
from elftools.elf.relocation import RelocationSection

ROOT = Path(__file__).resolve().parent.parent


def inspect(path: Path) -> dict:
    with path.open("rb") as f:
        elf = ELFFile(f)
        segs = []
        for seg in elf.iter_segments():
            if seg["p_type"] == "PT_LOAD":
                segs.append({
                    "vaddr": seg["p_vaddr"],
                    "memsz": seg["p_memsz"],
                    "filesz": seg["p_filesz"],
                    "flags": seg["p_flags"],
                })
        symtab = elf.get_section_by_name(".symtab")
        dynsym = elf.get_section_by_name(".dynsym")
        symbols = len(symtab.iter_symbols()) if symtab else 0
        dyn = len(dynsym.iter_symbols()) if dynsym else 0
        relocs = 0
        reloc_sections = []
        for sec in elf.iter_sections():
            if isinstance(sec, RelocationSection):
                n = sec.num_relocations()
                relocs += n
                reloc_sections.append({"name": sec.name, "count": n})
        funcs = 0
        if symtab:
            for s in symtab.iter_symbols():
                if s["st_info"]["type"] == "STT_FUNC" and s["st_value"]:
                    funcs += 1
        return {
            "file": str(path),
            "class": elf.elfclass,
            "machine": elf["e_machine"],
            "entry": elf["e_entry"],
            "load_segments": segs,
            "symbols": symbols,
            "dynamic_symbols": dyn,
            "function_symbols": funcs,
            "relocations": relocs,
            "relocation_sections": reloc_sections[:12],
        }


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", type=Path, default=ROOT / "data" / "botw160")
    args = ap.parse_args()
    elf_dir = args.data / "elf"
    if not elf_dir.is_dir():
        raise SystemExit(f"no elf dir at {elf_dir}; run tools/import_botw.py first")
    out = {}
    for name in ("main", "sdk", "subsdk0"):
        p = elf_dir / f"{name}.elf"
        if p.is_file():
            out[name] = inspect(p)
    print(json.dumps(out, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
