#!/usr/bin/env python3
"""Compile the RomFS index.json into a compact, preloadable binary index."""
from __future__ import annotations

import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main() -> int:
    src = ROOT / "data" / "botw160" / "romfs" / "index.json"
    out = ROOT / "build" / "botw-fs" / "romfs-index.bin"
    index = json.loads(src.read_text())
    files = sorted(index["files"], key=lambda f: f["path"].encode())
    strings = bytearray()
    entries = []
    for f in files:
        name = f["path"].encode()
        entries.append((f["offset"], f["size"], len(strings), len(name)))
        strings += name + b"\0"
    header_len = 24
    entries_off = header_len
    strings_off = entries_off + len(entries) * 24
    buf = bytearray()
    buf += b"NXROMFS1"
    buf += struct.pack("<IIIII", 1, len(entries), entries_off, strings_off, len(strings))
    for off, size, noff, nlen in entries:
        buf += struct.pack("<QQII", off, size, noff, nlen)
    buf += strings
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(buf)
    print(f"{out}: {len(entries)} files, {len(buf)} bytes (strings {len(strings)})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
