#!/usr/bin/env python3
"""Build a local RomFS overlay from resource archives packed inside Bootup packs.

BOTW 1.6.0 keeps some independently-addressable archives (System/GSys/…,
System/KSys/U-King…, and the Agl archive) inside Pack/Bootup*.pack.  The game
also probes them as standalone RomFS files; when the dump's file table does not
list them the probes fail and boot stops at resource registration.  Extract the
members as stored (the payload is Yaz0-compressed and the game decompresses it
itself) and write them to build/botw-fs/overlay.bin plus an overlay-index.json.
The index compiler folds these entries into romfs-index.bin with bit 63 set; the
runtime serves them from overlay.bin.

Only local game data is read; nothing derived is committed.
"""
from __future__ import annotations

import json
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ROMFS = ROOT / "data" / "botw160" / "romfs" / "index.json"
ROMFS_BIN = ROOT / "data" / "botw160" / "romfs" / "romfs.bin"
OUT_DIR = ROOT / "build" / "botw-fs"
OUT_BIN = OUT_DIR / "overlay.bin"
OUT_INDEX = OUT_DIR / "overlay-index.json"


def parse_sarc(b: bytes):
    magic, _hs, _bom, _fsize, data_off, _ver, _res = struct.unpack_from(
        "<4sHHIIHH", b, 0
    )
    if magic != b"SARC":
        return [], data_off
    m, hs, nodes, _key = struct.unpack_from("<4sHHI", b, 0x14)
    if m != b"SFAT":
        return [], data_off
    nodes_off = 0x14 + hs
    names_off = nodes_off + nodes * 0x10
    m2, nhs, _r = struct.unpack_from("<4sHH", b, names_off)
    if m2 != b"SFNT":
        return [], data_off
    names = []
    p = names_off + nhs
    for _ in range(nodes):
        e = b.index(b"\0", p)
        names.append(b[p:e].decode("utf-8", "replace"))
        p = e + 1
        while p % 4:
            p += 1
    out = []
    for i, name in enumerate(names):
        _h, _attr, start, end = struct.unpack_from("<IIII", b, nodes_off + i * 0x10)
        out.append((name, b[data_off + start:data_off + end]))
    return out, data_off


def main() -> int:
    index = json.loads(ROMFS.read_text())
    files = {f["path"]: f for f in index["files"]}
    with ROMFS_BIN.open("rb") as fh:
        packs = [
            f for f in index["files"]
            if f["path"].startswith("Pack/Bootup") and f["path"].endswith(".pack")
        ]
        blobs = []
        entries = []
        seen = set()
        for f in packs:
            fh.seek(f["offset"])
            b = fh.read(f["size"])
            members, _ = parse_sarc(b)
            if not members:
                print(f"warning: {f['path']} is not a SARC (magic {b[:4]!r})")
                continue
            for name, raw in members:
                if not name or name.endswith("/") or "/" not in name:
                    continue
                # The packs are virtual filesystems layered over content:/: the
                # game probes these member paths through fs when its own archive
                # layer does not resolve them.  Serve the bytes as stored (Yaz0
                # streams included) unless the RomFS already lists the path.
                if name in files or name in seen:
                    continue
                seen.add(name)
                off = sum(len(x) for x in blobs)
                blobs.append(raw)
                entries.append({"path": name, "offset": off, "size": len(raw)})
        OUT_BIN.write_bytes(b"".join(blobs))
        OUT_INDEX.write_text(json.dumps(entries, indent=1))
        print(f"{OUT_BIN}: {len(blobs)} members, {OUT_BIN.stat().st_size} bytes")
        for e in entries[:20]:
            print(f"  {e['path']} ({e['size']})")
        if len(entries) > 20:
            print(f"  ... {len(entries) - 20} more")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
