"""Reader for the native build's TOTKTAB1 runtime tables (symbols/relocations).

Layout from MacNativeGames ``games/totk/runtime/loader.c`` (MIT):
  header 64 B, module record 208 B, TablesSymbol 24 B, Reloc 24 B.
These tables describe the *verified rewrites*; the lifter uses them for symbol
names, import resolution and relocation semantics, not for the emitted bytes.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass, field

HEADER = struct.Struct("<8s8sIIQQQQQ")
MODULE = struct.Struct("<16s72s13Q4I")
SYMBOL = struct.Struct("<QQIBBBB")
RELOC = struct.Struct("<QIIq")


@dataclass
class Symbol:
    value: int
    size: int
    name: str
    defined: bool
    binding: int
    type: int


@dataclass
class Reloc:
    where: int
    kind: int
    symbol: int
    addend: int


@dataclass
class Module:
    name: str
    digest: str
    file_size: int
    text_end: int
    ro_off: int
    data_off: int
    patch_off: int
    key_off: int
    init: int
    init_array: int
    init_size: int
    symbols: list[Symbol] = field(default_factory=list)
    relocs: list[Reloc] = field(default_factory=list)


def load(path: str) -> dict[str, Module]:
    b = open(path, "rb").read()
    magic, version, nmodule, fmt, probe_plt, probe_slot, strings, strings_size, size = HEADER.unpack_from(b, 0)
    if magic != b"TOTKTAB1" or fmt != 1:
        raise ValueError("not a TOTKTAB1 table")
    if size != len(b):
        raise ValueError("table size mismatch")
    strtab = b[strings : strings + strings_size]
    modules: dict[str, Module] = {}
    for i in range(nmodule):
        off = HEADER.size + i * MODULE.size
        (name, digest, file_size, text_end, ro_off, data_off, patch_off, key_off,
         init, ctor_flag, init_array, init_size, sym_off, rel_off, gate_off,
         nsym, nreloc, ngate, _reserved) = MODULE.unpack_from(b, off)
        name_s = name.split(b"\0")[0].decode()
        if gate_off:
            pass  # native gates are intentionally ignored
        m = Module(
            name=name_s,
            digest=digest.split(b"\0")[0].decode(),
            file_size=file_size,
            text_end=text_end,
            ro_off=ro_off,
            data_off=data_off,
            patch_off=patch_off,
            key_off=key_off,
            init=init,
            init_array=init_array,
            init_size=init_size,
        )
        for k in range(nsym):
            value, sz, name_off, defined, binding, typ, _pad = SYMBOL.unpack_from(b, sym_off + k * SYMBOL.size)
            end = strtab.find(b"\0", name_off)
            m.symbols.append(Symbol(value, sz, strtab[name_off:end].decode(), bool(defined), binding, typ))
        for k in range(nreloc):
            where, kind, symbol, addend = RELOC.unpack_from(b, rel_off + k * RELOC.size)
            m.relocs.append(Reloc(where, kind, symbol, addend))
        modules[name_s] = m
    return modules
