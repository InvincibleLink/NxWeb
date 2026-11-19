#!/usr/bin/env python3
"""Import and verify the BOTW 1.6.0 build artefacts produced by MacNativeGames.

Nothing is copied: the 14 GB RomFS and the module images are symlinked into
``data/botw160`` (gitignored). Verification uses the MIT reference project's
expected-v1.6.0.json hashes for the small ExeFS files. The full RomFS hash is
optional (``--full``, several minutes).

Run: .venv/bin/python tools/import_botw.py
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BUILD = Path("BotW_build/totk")
DEFAULT_EXPECTED = Path(
    "expected-v1.6.0.json"
)


def sha256(path: Path, chunk: int = 8 << 20) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            b = f.read(chunk)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def link(src: Path, dst: Path) -> None:
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.is_symlink() or dst.exists():
        if dst.resolve() == src.resolve():
            return
        if dst.is_dir() and not dst.is_symlink():
            raise SystemExit(f"refusing to replace directory {dst}")
        dst.unlink()
    os.symlink(src, dst)


def tree_files(root: Path) -> dict[str, str]:
    out: dict[str, str] = {}
    for p in sorted(root.rglob("*")):
        if p.is_file() and not p.is_symlink():
            out[str(p.relative_to(root))] = sha256(p)
    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", type=Path, default=DEFAULT_BUILD, help="BotW_build/totk")
    ap.add_argument("--expected", type=Path, default=DEFAULT_EXPECTED)
    ap.add_argument("--out", type=Path, default=ROOT / "data" / "botw160")
    ap.add_argument("--full", action="store_true", help="also hash the 14 GB RomFS")
    args = ap.parse_args()

    if not args.build.is_dir():
        raise SystemExit(f"build folder not found: {args.build}")
    expected = json.loads(args.expected.read_text())
    extracted = args.build / "extracted" / "botw160"
    out = args.out
    out.mkdir(parents=True, exist_ok=True)

    problems: list[str] = []

    # 1. ExeFS modules (original NSO files, not the Apple-rewritten ones).
    exefs = extracted / "exefs"
    for name, want in expected.get("exefs_sha256", {}).items():
        p = exefs / name
        if not p.is_file():
            problems.append(f"missing exefs/{name}")
            continue
        got = sha256(p)
        status = "ok" if got == want else "MISMATCH"
        print(f"exefs/{name:12s} {got[:16]}… {status}")
        if got != want:
            problems.append(f"exefs/{name} hash mismatch")
    link(exefs, out / "exefs")

    # 2. ELF + inventory (symbols, segments, relocations) for the lifter.
    elf = extracted / "elf"
    if not elf.is_dir():
        problems.append("missing extracted/botw160/elf")
    else:
        link(elf, out / "elf")
        print(f"elf: {len(list(elf.glob('*')))} files")

    # 3. RomFS image + index.
    romfs = extracted / "romfs"
    if not (romfs / "romfs.bin").is_file():
        problems.append("missing extracted/botw160/romfs/romfs.bin")
    else:
        link(romfs, out / "romfs")
        size = (romfs / "romfs.bin").stat().st_size
        print(f"romfs.bin: {size/1e9:.2f} GB")
        want = expected.get("romfs", {}).get("size")
        if want and size != want:
            problems.append(f"romfs size {size} != expected {want}")
        if args.full:
            print("hashing romfs.bin (this takes a few minutes)…")
            got = sha256(romfs / "romfs.bin")
            print("romfs sha256", got[:16], "ok" if got == expected["romfs"]["sha256"] else "MISMATCH")
            if got != expected["romfs"]["sha256"]:
                problems.append("romfs sha256 mismatch")
        else:
            print("romfs sha256: skipped (use --full)")

    # 4. Shared fonts and the tables the native build generated (reference only).
    fonts = args.build / "extracted" / "firmware" / "shared-fonts"
    if fonts.is_dir():
        link(fonts, out / "shared-fonts")
    else:
        problems.append("missing shared-fonts")

    for rel in ("build/game-data/botw160", "build/shader-seed", "rewritten/botw160", "assets"):
        src = args.build / rel
        if src.exists():
            link(src, out / "native-reference" / rel.replace("/", "-"))

    source = args.build / "assets" / "shader_list.tsv"
    if source.is_file():
        link(source, out / "shader_list.tsv")

    manifest = {
        "title": "The Legend of Zelda: Breath of the Wild",
        "version": "1.6.0",
        "title_id": expected.get("title_id"),
        "build_number": expected.get("version"),
        "source_build": str(args.build),
        "expected": str(args.expected),
        "verified": {
            "exefs": not any("exefs" in p for p in problems),
            "romfs_size": not any("romfs" in p for p in problems),
            "romfs_sha256": "full" if (args.full and not any("romfs" in p for p in problems)) else "skipped",
        },
        "modules": ["main", "sdk", "subsdk0"],
        "entry_symbol": "_ZN2nn4init5StartEmmPFvvES2_",
        "problems": problems,
    }
    (out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")

    print("\nimported into", out)
    if problems:
        print("PROBLEMS:")
        for p in problems:
            print("  -", p)
        return 1
    print("all checked artefacts verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
