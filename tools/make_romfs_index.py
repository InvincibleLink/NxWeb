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
    files = list(index["files"])
    # Optional local overlay (resource archives extracted from Bootup packs).
    # Bit 63 marks an offset into overlay.bin rather than romfs.bin.
    overlay_src = ROOT / "build" / "botw-fs" / "overlay-index.json"
    if overlay_src.exists():
        for e in json.loads(overlay_src.read_text()):
            files.append({"path": e["path"], "offset": e["offset"] | (1 << 63),
                          "size": e["size"]})
    files.sort(key=lambda f: f["path"].encode())
    strings = bytearray()
    entries = []
    for f in files:
        name = f["path"].encode()
        entries.append((f["offset"], f["size"], len(strings), len(name)))
        strings += name + b"\0"
    # Magic (8) + five u32 fields (version, count, entries_off, strings_off,
    # strings_len) = 28 bytes.  The reader indexes entries at entries_off, so
    # this must match the bytes actually written (an earlier 24 here shifted
    # every entry by four bytes and made every lookup miss).
    header_len = 28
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
