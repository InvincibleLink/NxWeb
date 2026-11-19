"""NSO0 image loader and MOD0/eh_frame_hdr function discovery.

The decoding and eh_frame_hdr walk follow MacNativeGames'
``games/totk/third_party/d2r/nsoimg.py`` (MIT, Copyright (c) 2026 MacNativeGames
contributors). Reimplemented here so the lifter has no dependency on that tree.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass

import lz4.block

NSO_MAGIC = b"NSO0"
MOD0_MAGIC = b"MOD0"


@dataclass
class Nso:
    path: str
    image: bytes
    text_end: int
    bss: int
    build_id: bytes

    @property
    def image_size(self) -> int:
        return len(self.image)


def load(path: str) -> Nso:
    d = open(path, "rb").read()
    if d[:4] != NSO_MAGIC:
        raise ValueError(f"{path}: not an NSO0 file")
    flags = struct.unpack_from("<I", d, 0xC)[0]
    segs = [struct.unpack_from("<III", d, 0x10 + i * 0x10) for i in range(3)]
    bss = struct.unpack_from("<I", d, 0x3C)[0]
    csz = struct.unpack_from("<III", d, 0x60)
    img = bytearray(segs[2][1] + segs[2][2] + bss)
    for i, (fo, mo, sz) in enumerate(segs):
        raw = d[fo : fo + csz[i]]
        if (flags >> i) & 1:
            raw = lz4.block.decompress(raw, uncompressed_size=sz)
        img[mo : mo + sz] = raw
    # NSO build id lives at +0x40, 0x20 bytes.
    build_id = d[0x40:0x60] if len(d) >= 0x60 else b""
    text_end = segs[0][1] + segs[0][2]
    return Nso(path=path, image=bytes(img), text_end=text_end, bss=bss, build_id=build_id)


def mod0(img: bytes) -> int:
    m0 = struct.unpack_from("<I", img, 4)[0]
    if img[m0 : m0 + 4] != MOD0_MAGIC:
        raise ValueError("MOD0 not found")
    return m0


def _read_encoded(img: bytes, off: int, enc: int, base: int) -> tuple[int, int]:
    fmt, app = enc & 0xF, enc & 0x70
    if fmt == 0x3:
        v, sz = struct.unpack_from("<I", img, off)[0], 4
    elif fmt == 0xB:
        v, sz = struct.unpack_from("<i", img, off)[0], 4
    elif fmt == 0x4:
        v, sz = struct.unpack_from("<Q", img, off)[0], 8
    else:
        raise ValueError(f"unsupported eh_frame pointer encoding {enc:#x}")
    if app == 0x10:
        v += off
    elif app == 0x30:
        v += base
    return v, sz


def func_starts(img: bytes, text_end: int) -> list[int]:
    """Sorted function entry offsets from MOD0 -> eh_frame_hdr (FDE start PCs)."""
    m0 = mod0(img)
    eh_frame_hdr = m0 + struct.unpack_from("<i", img, m0 + 16)[0]
    if img[eh_frame_hdr : eh_frame_hdr + 4] != b"\x01\x1b\x03\x3b":
        # The standard encoding is 0x01 0x1b 0x03 0x3b; still parse generically below.
        pass
    _, penc, cenc, tenc = img[eh_frame_hdr : eh_frame_hdr + 4]
    o = eh_frame_hdr + 4
    _, s = _read_encoded(img, o, penc, eh_frame_hdr)
    o += s
    nfde, s = _read_encoded(img, o, cenc, eh_frame_hdr)
    o += s
    starts = set()
    for _ in range(nfde):
        a, s = _read_encoded(img, o, tenc, eh_frame_hdr)
        o += s
        _, s = _read_encoded(img, o, tenc, eh_frame_hdr)
        o += s
        if a < text_end:
            starts.add(a)
    return sorted(starts)


def add_call_targets(img: bytes, text_end: int, starts: list[int]) -> list[int]:
    """Add the targets the AOT table needs beyond eh_frame functions.

    Keep eh_frame functions intact (intra-function branches become gotos).
    Add: every BL target (local subroutines), and any branch target outside
    every eh_frame function (PLT stubs, jump-table tails in gaps).
    """
    import bisect
    from capstone import Cs, CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN
    primary = sorted(starts)
    md = Cs(CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN)
    md.detail = True
    md.skipdata = True
    out = set(primary)

    def primary_of(t: int):
        i = bisect.bisect_right(primary, t) - 1
        if i < 0:
            return (0, 0)
        end = primary[i + 1] if i + 1 < len(primary) else text_end
        return (primary[i], end)

    for ins in md.disasm(img[:text_end], 0):
        mn = ins.mnemonic
        if not (mn in ("b", "bl", "cbz", "cbnz", "tbz", "tbnz") or mn.startswith("b.")):
            continue
        ops = ins.operands
        t = None
        if mn in ("tbz", "tbnz") and len(ops) >= 3:
            t = ops[2].imm
        elif ops and ops[-1].type == 2:
            t = ops[-1].imm
        if t is None or not (0 < t < text_end and t % 4 == 0):
            continue
        src_start, src_end = primary_of(ins.address)
        if mn == "bl" or not (src_start <= t < src_end):
            out.add(t)
    return sorted(out)


def init_array(img: bytes) -> tuple[int, int]:
    """MOD0 -> DT_INIT_ARRAY offset and size (module-relative)."""
    m0 = mod0(img)
    dynamic = m0 + struct.unpack_from("<i", img, m0 + 12)[0]
    init_array = init_array_size = 0
    # Elf64_Dyn: d_tag (8 signed), d_val/d_ptr (8)
    for i in range(0, 0x200, 16):
        tag, val = struct.unpack_from("<qQ", img, dynamic + i)
        if tag == 0:
            break
        if tag == 25:  # DT_INIT_ARRAY
            init_array = val
        elif tag == 27:  # DT_INIT_ARRAYSZ
            init_array_size = val
    return init_array, init_array_size
