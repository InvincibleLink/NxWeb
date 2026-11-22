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
    # Function-pointer targets in rodata/data are recovered from the module's
    # relocations (see lift_nso.pointer_targets), not by scanning raw words:
    # the NSO image holds unrelocated data, and arbitrary integers look like
    # code pointers. Extras are entry copies, so they must not split eh_frame
    # functions.
    return sorted(out), []


def pointer_targets(module: str, tabmods, text_end: int, primary_starts: list[int]) -> list[int]:
    """Interior code pointers taken from the verified relocation tables.

    The NSO image stores data before rtld runs, so scanning it for 8-byte values
    is wrong (small integers look like code pointers). The reference tables keep
    the relocations: R_AARCH64_RELATIVE addends and ABS64/GLOB_DAT symbols that
    land inside the module's text are real function pointers (vtables, callback
    slots, jump tables). Those that are not already primary entries become the
    extra entry copies the dispatcher needs.
    """
    starts = set(primary_starts)
    table = tabmods.get(module)
    if table is None:
        return []
    defined: dict[str, tuple[str, int]] = {}
    for name, m in tabmods.items():
        for s in m.symbols:
            if s.defined:
                defined.setdefault(s.name, (name, s.value))
    extra: set[int] = set()
    for r in table.relocs:
        t = None
        if r.kind == 1027:  # R_AARCH64_RELATIVE
            t = r.addend
        elif 0 <= r.symbol < len(table.symbols):
            s = table.symbols[r.symbol]
            if s.defined:
                t = s.value + r.addend
            else:
                where = defined.get(s.name)
                if where is not None and where[0] == module:
                    t = where[1] + r.addend
        if t is None or t == 0 or t % 4:
            continue
        if 0 < t < text_end and t not in starts:
            extra.add(t)
    return sorted(extra)


def jump_table_targets(img: bytes, starts: list[int], text_end: int) -> list[int]:
    """Case labels reached through computed `br` jump tables.

    Nintendo's SDK emits: adrp/add a table base, `ldrsw xN, [base, xIdx, lsl #2]`,
    `add xT, xN, base`, `br xT`. The table holds signed 32-bit offsets from its
    base; entries that land inside the containing function are case labels the
    dispatcher needs as entry copies (they are interior to eh_frame functions).
    """
    import bisect
    import struct
    from capstone import Cs, CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN
    primary = sorted(starts)
    start_set = set(primary)
    md = Cs(CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN)
    md.detail = True
    md.skipdata = True

    def fn_range(t: int) -> tuple[int, int]:
        i = bisect.bisect_right(primary, t) - 1
        if i < 0:
            return (0, 0)
        return (primary[i], primary[i + 1] if i + 1 < len(primary) else text_end)

    # A streaming register-provenance pass over the whole image. Tracking a
    # short window ending at `br` is not enough: the table base is established
    # dozens of instructions earlier (adrp/add), and an unrelated `ldr` in
    # between used to clear it. `const` remembers known constant addresses,
    # `derived` remembers "this register currently holds a jump-table base".
    const: dict[str, int] = {}
    derived: dict[str, int] = {}
    out: set[int] = set()

    def canon(name: str | None) -> str | None:
        if name and name[0] == "w":
            return "x" + name[1:]
        return name

    def reg(op) -> str | None:
        try:
            return canon(md.reg_name(op.reg))
        except Exception:
            return None

    def kill(d: str | None) -> None:
        if d:
            const.pop(d, None)
            derived.pop(d, None)

    for ins in md.disasm(img[:text_end], 0):
        if ins.id == 0:  # skipdata byte
            continue
        if ins.address in start_set:
            const.clear()
            derived.clear()
        mn = ins.mnemonic
        ops = ins.operands
        if mn == "adrp" and len(ops) >= 2 and ops[1].type == 2:
            d = reg(ops[0])
            kill(d)
            if d:
                const[d] = ops[1].imm
            continue
        if mn == "add" and len(ops) >= 3 and ops[1].type == 1:
            d, s = reg(ops[0]), reg(ops[1])
            if ops[2].type == 2:  # add d, s, #imm
                if d:
                    if s in const:
                        const[d] = const[s] + ops[2].imm
                    else:
                        const.pop(d, None)
                    derived.pop(d, None)
            elif ops[2].type == 1:  # add d, s, r: `add xT, xN, xTable`
                other = reg(ops[2])
                src = derived.get(s) if s in derived else derived.get(other)
                derived.pop(d, None)
                const.pop(d, None)
                if d and src is not None:
                    derived[d] = src
            else:
                kill(d)
            continue
        if mn == "mov" and len(ops) >= 2 and ops[1].type == 1:
            d, s = reg(ops[0]), reg(ops[1])
            # Read the source before killing the destination: `mov x8, x8` and
            # the SDK's `mov x13, x8` alias pattern must not lose the value.
            vals = (const.get(s), derived.get(s))
            kill(d)
            if d:
                if vals[0] is not None:
                    const[d] = vals[0]
                if vals[1] is not None:
                    derived[d] = vals[1]
            continue
        if mn in ("ldrsw", "ldr") and len(ops) >= 2 and ops[1].type == 3:
            mem = ops[1].mem
            b = canon(md.reg_name(mem.base)) if mem.base else None
            d = reg(ops[0])
            # The base may be the destination itself (`ldrsw x8, [x8, x10,
            # lsl #2]`), so resolve the address before invalidating the target.
            base = const.get(b) if b else None
            kill(d)
            if base is not None and mem.index and b and d:
                addr = base + (mem.disp or 0)
                const[d] = addr
                derived[d] = addr
            continue
        if mn == "br":
            r = reg(ops[0]) if ops else None
            table = derived.get(r) if r else None
            if table is not None:
                fn_start, fn_end = fn_range(ins.address)
                miss = 0
                for k in range(4096):
                    off = table + 4 * k
                    if off + 4 > len(img):
                        break
                    v = struct.unpack_from("<i", img, off)[0]
                    t = table + v
                    if fn_start <= t < fn_end and t % 4 == 0 and t not in start_set:
                        out.add(t)
                        miss = 0
                    else:
                        miss += 1
                        if miss > 16:
                            break
            continue
        if mn in ("bl", "blr"):
            # Caller-saved registers are clobbered by the callee.
            for i in range(19):
                const.pop(f"x{i}", None)
                derived.pop(f"x{i}", None)
            continue
        # Any other instruction with a register destination invalidates it.
        if not ops:
            continue
        try:
            d = md.reg_name(ops[0].reg) if ops[0].type == 1 else None
        except Exception:
            d = None
        if d:
            kill(canon(d))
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
