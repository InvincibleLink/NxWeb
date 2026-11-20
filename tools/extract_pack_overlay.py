#!/usr/bin/env python3
"""Build a local RomFS overlay from resource archives packed inside Bootup packs.

BOTW 1.6.0 keeps some independently-addressable archives (System/GSys/…,
System/KSys/U-King…, and the Agl archive) inside Pack/Bootup*.pack.  The game
also probes them as standalone RomFS files; when the dump's file table does not
list them the probes fail and boot stops at resource registration.  Extract the
members, decompress them (pack members use a Yaz0 variant: bit 1 = literal,
0 = back-reference, and the extended-length byte follows the low offset byte),
and write them to build/botw-fs/overlay.bin plus an overlay-index.json.  The
index compiler folds these entries into romfs-index.bin with bit 63 set; the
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


def yaz0(data: bytes) -> bytes:
    if data[:4] != b"Yaz0":
        return data
    size = struct.unpack_from(">I", data, 4)[0]
    out = bytearray()
    i = 0x10
    while len(out) < size:
        ctl = data[i]
        i += 1
        for bit in range(7, -1, -1):
            if len(out) >= size:
                break
            if (ctl >> bit) & 1:
                out.append(data[i])
                i += 1
            else:
                b1 = data[i]
                i += 1
                n = b1 >> 4
                if n == 0:
                    lo = data[i]
                    i += 1
                    n = data[i] + 0x12
                    i += 1
                else:
                    n += 2
                    lo = data[i]
                    i += 1
                off = ((b1 & 0xF) << 8 | lo) + 1
                if off > len(out):
                    raise ValueError("bad Yaz0 back-reference")
                for _ in range(n):
                    out.append(out[-off])
    return bytes(out)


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
            for name, raw in members:
                if not (name.startswith("System/") and name.endswith((".ssarc", ".sarc"))):
                    continue
                if name in files or name in seen:
                    continue
                seen.add(name)
                try:
                    dec = yaz0(raw)
                except ValueError as exc:
                    print(f"skip {name}: {exc}")
                    continue
                off = sum(len(x) for x in blobs)
                blobs.append(dec)
                entries.append({"path": name, "offset": off, "size": len(dec)})
        OUT_BIN.write_bytes(b"".join(blobs))
        OUT_INDEX.write_text(json.dumps(entries, indent=1))
        print(f"{OUT_BIN}: {len(blobs)} members, {OUT_BIN.stat().st_size} bytes")
        for e in entries:
            print(f"  {e['path']} ({e['size']})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
