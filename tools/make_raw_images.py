#!/usr/bin/env python3
"""Decompress NSO modules into raw guest images (data/botw160/raw/*.img)."""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools" / "lifter"))
from nso import load  # noqa: E402


def main() -> int:
    data = ROOT / "data" / "botw160"
    out = data / "raw"
    out.mkdir(parents=True, exist_ok=True)
    for name in ("main", "sdk", "subsdk0"):
        n = load(str(data / "exefs" / name))
        p = out / f"{name}.img"
        p.write_bytes(n.image)
        print(f"{p}: {len(n.image):,} bytes text_end={n.text_end:#x}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
