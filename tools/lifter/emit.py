"""AArch64 -> C emitter (initial subset).

The emitted C operates on ``Ctx`` and calls helpers from runtime/include.
Control flow inside a function uses goto labels; calls and indirect branches go
through the generated guest-PC dispatch table.
"""
from __future__ import annotations

import re
from dataclasses import dataclass, field

from capstone import Cs, CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN
from capstone.arm64 import (
    ARM64_OP_REG, ARM64_OP_IMM, ARM64_OP_MEM, ARM64_OP_FP, ARM64_OP_CIMM,
    ARM64_EXT_UXTB, ARM64_EXT_UXTH, ARM64_EXT_UXTW, ARM64_EXT_UXTX,
    ARM64_EXT_SXTB, ARM64_EXT_SXTH, ARM64_EXT_SXTW, ARM64_EXT_SXTX,
    ARM64_SFT_LSL, ARM64_SFT_LSR, ARM64_SFT_ASR, ARM64_SFT_ROR, ARM64_SFT_MSL,
)

# Capstone condition enum: INVALID=0, EQ=1 ... NV=16.
COND_NAMES = ["eq", "ne", "cs", "cc", "mi", "pl", "vs", "vc",
              "hi", "ls", "ge", "lt", "gt", "le", "al", "nv"]

EXT = {
    ARM64_EXT_UXTB: ("nx_zext", 8), ARM64_EXT_UXTH: ("nx_zext", 16),
    ARM64_EXT_UXTW: ("nx_zext", 32), ARM64_EXT_UXTX: ("nx_zext", 64),
    ARM64_EXT_SXTB: ("nx_sext", 8), ARM64_EXT_SXTH: ("nx_sext", 16),
    ARM64_EXT_SXTW: ("nx_sext", 32), ARM64_EXT_SXTX: ("nx_sext", 64),
}

FUNC_REGS = {"fp": 29, "lr": 30}
_EMIT_ERRORS = 0


_VEC = re.compile(r"v(\d+)\.(\d+)?([bhsdq])(?:\[(0x[0-9a-fA-F]+|\d+)\])?")


def vec_info(text: str):
    m = _VEC.search(text)
    if not m:
        return None
    return {
        "n": int(m.group(1)),
        "lanes": int(m.group(2)) if m.group(2) else 1,
        "elem": m.group(3),
        "idx": int(m.group(4), 0) if m.group(4) else None,
    }


def regnum(ins, op) -> int | None:
    name = ins.reg_name(op.reg)
    if name is None:
        return None
    if name in FUNC_REGS:
        return FUNC_REGS[name]
    if name in ("sp",):
        return 31
    if name in ("xzr", "wzr"):
        return None
    if name[0] in "xw" and name[1:].isdigit():
        return int(name[1:])
    return None


def is_w(ins, op) -> bool:
    name = ins.reg_name(op.reg) or ""
    return name.startswith("w")


def is_v(ins, op) -> bool:
    if op.type != ARM64_OP_REG:
        return False
    name = ins.reg_name(op.reg) or ""
    return name[:1] in ("v", "q", "d", "s", "h", "b") and name[1:].isdigit()


def is_vec(ins, op) -> bool:
    if op.type != ARM64_OP_REG:
        return False
    name = ins.reg_name(op.reg) or ""
    return name.startswith("v") and name[1:].isdigit()


@dataclass
class Function:
    start: int
    end: int
    insns: list = field(default_factory=list)


class Emitter:
    def __init__(self, module: str, base: int, image: bytes, starts: set[int], text_end: int,
                 jump_targets: list[int] | None = None,
                 probes: dict[int, list[dict]] | None = None):
        self.module = module
        self.base = base
        self.image = image
        self.starts = starts
        self.text_end = text_end
        self.jump_targets = list(jump_targets) if jump_targets else []
        # Diagnostic probes keyed by module-relative instruction offset. They
        # live in tools/lifter/probes.json, not in the generated parts, so a
        # relift keeps them (the generated trees are disposable).
        self.probes = probes or {}
        self.md = Cs(CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN)
        self.md.detail = True
        self.md.skipdata = True
        self.out: list[str] = []
        self.indent = 1
        self.cur_pc = -1
        self.labels: set[int] = set()
        self.fn_start = 0
        self.fn_end = 0
        self.insn_addrs: set[int] = set()
        self.terminated = False
        self.all_labels = False
        self.block_starts: set[int] = set()

    # ---------- output helpers ----------
    def w(self, s: str, ind: int | None = None):
        self.out.append("  " * (self.indent if ind is None else ind) + s)

    def set_pc(self, off: int):
        if off != self.cur_pc:
            self.w(f"c->pc = {self.base + off:#x}ull;")
            self.cur_pc = off

    # ---------- register helpers ----------
    def rv(self, ins, op, bits_hint: int | None = None) -> str:
        if op.type == ARM64_OP_IMM:
            return f"{op.imm & 0xFFFFFFFFFFFFFFFF:#x}ull"
        name = ins.reg_name(op.reg) or ""
        if name in ("xzr", "wzr"):
            return "0"
        if name == "sp":
            return "c->sp"
        if name in FUNC_REGS:
            return f"c->x[{FUNC_REGS[name]}]"
        if name.startswith("w"):
            return f"((uint32_t)c->x[{int(name[1:])}])"
        if name.startswith("x"):
            return f"c->x[{int(name[1:])}]"
        if name.startswith("q"):
            return f"(*(V128*)&c->v[{int(name[1:])}])"
        if name.startswith("d"):
            return f"(c->v[{int(name[1:])}].fd[0])"
        if name.startswith("s"):
            return f"(c->v[{int(name[1:])}].fs[0])"
        raise NotImplementedError(f"register {name}")

    def vrv(self, ins, op) -> str:
        name = ins.reg_name(op.reg) or ""
        return f"c->v[{int(name[1:])}]"

    def fval(self, ins, op) -> str:
        if op.type == ARM64_OP_FP:
            return repr(float(op.fp))
        return self.rv(ins, op)

    def vindex(self, ins, op) -> int | None:
        vi = getattr(op, "vector_index", -1)
        return None if vi is None or vi < 0 else vi

    def wr(self, ins, op, expr: str, bits: int):
        name = ins.reg_name(op.reg) or ""
        if name in ("xzr", "wzr"):
            return
        if name == "sp":
            self.w(f"c->sp = ({expr});")
        elif name.startswith("w"):
            self.w(f"c->x[{int(name[1:])}] = (uint32_t)({expr});")
        elif name.startswith("x") or name in FUNC_REGS:
            n = FUNC_REGS.get(name, int(name[1:]) if name[1:].isdigit() else None)
            self.w(f"c->x[{n}] = ({expr});")
        elif name.startswith("q") or name.startswith("d") or name.startswith("s"):
            raise NotImplementedError("vector destination via wr")
        else:
            raise NotImplementedError(f"dest register {name}")

    def vwr(self, ins, op, expr: str):
        name = ins.reg_name(op.reg) or ""
        self.w(f"c->v[{int(name[1:])}] = ({expr});")

    def bits_of(self, ins, op) -> int:
        return 32 if is_w(ins, op) else 64

    def pair_stride(self, ins, op) -> int:
        name = ins.reg_name(op.reg) or ""
        if name.startswith("q"):
            return 16
        if name.startswith(("w", "s")):
            return 4
        return 8

    def shifted(self, ins, op, bits: int) -> str:
        base = self.rv(ins, op)
        ext = getattr(op, "ext", 0)
        if ext:
            fn, eb = EXT.get(ext, (None, None))
            if fn:
                base = f"{fn}({base}, {eb})"
        sh = getattr(op, "shift", None)
        st = getattr(sh, "type", 0) if sh else 0
        sv = getattr(sh, "value", 0) if sh else 0
        if st == ARM64_SFT_LSL:
            return f"nx_lsl({base}, {sv}, {bits})"
        if st == ARM64_SFT_LSR:
            return f"nx_lsr({base}, {sv}, {bits})"
        if st == ARM64_SFT_ASR:
            return f"nx_asr({base}, {sv}, {bits})"
        if st == ARM64_SFT_ROR:
            return f"nx_ror({base}, {sv}, {bits})"
        return base

    # ---------- control flow ----------
    def branch_target(self, ins) -> int | None:
        if ins.mnemonic in ("tbz", "tbnz") and len(ins.operands) >= 3:
            return ins.operands[2].imm
        for op in ins.operands:
            if op.type == ARM64_OP_IMM:
                return op.imm
        return None

    def inside(self, target: int) -> bool:
        return self.fn_start <= target < self.fn_end and target in self.insn_addrs

    def emit_branch(self, ins, target: int, conditional: str | None = None):
        if target < ins.address:
            self.w(f"nx_tick(c, {self.base + ins.address:#x}ull);")
        if self.inside(target):
            cond = f"if ({conditional}) " if conditional else ""
            self.w(f"{cond}goto L_{target:x};")
        else:
            self.set_pc(ins.address)
            if conditional:
                self.w(f"if ({conditional}) {{ c->nx_next = {self.base + target:#x}ull; __attribute__((musttail)) return nx_dispatch(c); }}")
            else:
                self.w(f"c->nx_next = {self.base + target:#x}ull; __attribute__((musttail)) return nx_dispatch(c);")
                self.terminated = True

    # ---------- memory ----------
    def mem_addr(self, ins, op) -> str:
        base_reg = op.mem.base
        base = "0"
        if base_reg:
            nm = ins.reg_name(base_reg)
            if nm == "sp":
                base = "c->sp"
            elif nm in FUNC_REGS:
                base = f"c->x[{FUNC_REGS[nm]}]"
            else:
                base = f"c->x[{int(nm[1:])}]"
        disp = op.mem.disp
        expr = f"({base} + {disp})" if disp else base
        if op.mem.index:
            nm = ins.reg_name(op.mem.index) or ""
            if nm in ("xzr", "wzr"):
                idx = "0"
            elif nm in FUNC_REGS:
                idx = f"c->x[{FUNC_REGS[nm]}]"
            elif nm[:1] == "x" and nm[1:].isdigit():
                idx = f"c->x[{int(nm[1:])}]"
            elif nm[:1] == "w" and nm[1:].isdigit():
                idx = f"((uint32_t)c->x[{int(nm[1:])}])"
            else:
                raise NotImplementedError("mem index " + nm)
            sh = getattr(op, "shift", None)
            sv = getattr(sh, "value", 0) if sh else 0
            if sv:
                idx = f"nx_lsl({idx}, {sv}, 64)"
            expr = f"({expr} + {idx})"
        return expr

    NORM = {
        "ldar": "ldr", "ldaxr": "ldr", "ldxr": "ldr",
        "ldarb": "ldrb", "ldaxrb": "ldrb", "ldxrb": "ldrb",
        "ldarh": "ldrh", "ldaxrh": "ldrh", "ldxrh": "ldrh",
        "ldur": "ldr", "ldurb": "ldrb", "ldurh": "ldrh",
        "ldursb": "ldrsb", "ldursh": "ldrsh", "ldursw": "ldrsw",
        "stlr": "str", "stlxr": "str", "stxr": "str",
        "stlrb": "strb", "stlxrb": "strb", "stxrb": "strb",
        "stlrh": "strh", "stlxrh": "strh", "stxrh": "strh",
        "stur": "str", "sturb": "strb", "sturh": "strh",
    }

    def emit_ld_st(self, ins, mn: str, ops):
        pair = mn in ("ldp", "ldnp", "ldpsw", "stp", "stnp")
        exclusive = mn.startswith(("ldx", "ldax", "stx", "stlx"))
        if exclusive and not pair:
            self.emit_exclusive(ins, mn, ops)
            return
        mem = ops[2] if pair else (ops[1] if len(ops) > 1 else None)
        if mem is None:
            raise NotImplementedError(mn)
        base_mn = self.NORM.get(mn, mn)

        if not pair and mem.type != ARM64_OP_MEM:
            if mem.type == ARM64_OP_IMM and base_mn.startswith("ld"):
                self.set_pc(ins.address)
                addr = f"{self.base + mem.imm:#x}ull"
                self.emit_one_load(ins, ops[0], addr, base_mn)
                return
            raise NotImplementedError("load without memory operand")

        self.set_pc(ins.address)
        self.w("{")
        self.indent += 1
        writeback = getattr(ins, "writeback", False)
        post = getattr(ins, "post_index", False)
        imm_after = 0
        if post:
            for o in (ops[3:] if pair else ops[2:]):
                if o.type == ARM64_OP_IMM:
                    imm_after = o.imm
                    break
        base_reg = mem.mem.base
        base_name = ins.reg_name(base_reg) if base_reg else None
        if base_name == "sp":
            base_lv = "c->sp"
        elif base_name in FUNC_REGS:
            base_lv = f"c->x[{FUNC_REGS[base_name]}]"
        elif base_name and base_name[1:].isdigit():
            base_lv = f"c->x[{int(base_name[1:])}]"
        else:
            base_lv = "0"
        addr_expr = self.mem_addr(ins, mem)
        if writeback or pair:
            self.w(f"a = {addr_expr};")
            addr_expr = "a"

        stride = self.pair_stride(ins, ops[0])
        if mn == "ldpsw":
            for i, d in enumerate((ops[0], ops[1])):
                self.wr(ins, d, f"(uint64_t)(int64_t)(int32_t)nx_ld32(c, ({addr_expr} + {i * 4}))", 64)
        elif pair and base_mn.startswith("ld"):
            for i, d in enumerate((ops[0], ops[1])):
                self.emit_one_load(ins, d, f"({addr_expr} + {i * stride})", "ldr")
        elif pair:
            for i, s in enumerate((ops[0], ops[1])):
                self.emit_one_store(ins, s, f"({addr_expr} + {i * stride})", "str")
        elif base_mn.startswith("ld"):
            self.emit_one_load(ins, ops[0], addr_expr, base_mn)
        else:
            self.emit_one_store(ins, ops[0], addr_expr, base_mn)

        if mn.startswith(("ldar", "ldax")):
            self.w("__atomic_thread_fence(__ATOMIC_ACQUIRE);")
        if mn.startswith(("stlr", "stlx")):
            self.w("__atomic_thread_fence(__ATOMIC_RELEASE);")
        if writeback:
            self.w(f"{base_lv} += {imm_after};" if post else f"{base_lv} = a;")
        self.indent -= 1
        self.w("}")

    def emit_exclusive(self, ins, mn, ops):
        self.set_pc(ins.address)
        load = mn.startswith(("ldx", "ldax"))
        if load:
            dst = ops[0]
            mem = ops[-1]
            addr = self.mem_addr(ins, mem)
            name = ins.reg_name(dst.reg) or ""
            size = 1 if "b" in mn else 2 if "h" in mn else (8 if name.startswith("x") else 4)
            expr = f"nx_excl_load(c, {addr}, {size})"
            dname = ins.reg_name(dst.reg) or ""
            if dname in ("wzr", "xzr"):
                self.w(f"(void){expr};")
            else:
                self.wr(ins, dst, expr, 32 if size <= 4 else 64)
            if mn.startswith("ldax"):
                self.w("__atomic_thread_fence(__ATOMIC_ACQUIRE);")
        else:
            status, src, mem = ops[0], ops[1], ops[-1]
            addr = self.mem_addr(ins, mem)
            name = ins.reg_name(src.reg) or ""
            size = 1 if "b" in mn else 2 if "h" in mn else (8 if name.startswith("x") else 4)
            st = f"nx_excl_store(c, {addr}, {self.rv(ins, src)}, {size})"
            sname = ins.reg_name(status.reg) or ""
            if sname in ("wzr", "xzr"):
                self.w(f"(void){st};")
            else:
                self.wr(ins, status, st, 32)
            if mn.startswith("stlx"):
                self.w("__atomic_thread_fence(__ATOMIC_RELEASE);")

    def emit_one_load(self, ins, dst, addr, mn):
        name = ins.reg_name(dst.reg) or ""
        if name.startswith("q"):
            self.w(f"c->v[{int(name[1:])}] = nx_ld128(c, {addr});")
        elif name[:1] == "s" and name[1:].isdigit():
            # bit-cast: the load result is the raw 32-bit pattern, not an integer
            # to convert to float (0x3f800000 must become 1.0f, not 1.06535e9f).
            self.w(f"c->v[{int(name[1:])}].s[0] = nx_ld32(c, {addr});")
        elif name[:1] == "d" and name[1:].isdigit():
            self.w(f"c->v[{int(name[1:])}].d[0] = nx_ld64(c, {addr});")
        elif name[:1] == "h" and name[1:].isdigit():
            self.w(f"c->v[{int(name[1:])}].h[0] = nx_ld16(c, {addr});")
        elif name[:1] == "b" and name[1:].isdigit():
            self.w(f"c->v[{int(name[1:])}].b[0] = nx_ld8(c, {addr});")
        elif mn == "ldrsw":
            self.wr(ins, dst, f"(uint64_t)(int64_t)(int32_t)nx_ld32(c, {addr})", 64)
        elif mn == "ldrsb":
            self.wr(ins, dst, f"(uint64_t)(int64_t)(int8_t)nx_ld8(c, {addr})", 64 if not is_w(ins, dst) else 32)
        elif mn == "ldrsh":
            self.wr(ins, dst, f"(uint64_t)(int64_t)(int16_t)nx_ld16(c, {addr})", 64 if not is_w(ins, dst) else 32)
        elif mn == "ldrb":
            self.wr(ins, dst, f"(uint64_t)nx_ld8(c, {addr})", 32)
        elif mn == "ldrh":
            self.wr(ins, dst, f"(uint64_t)nx_ld16(c, {addr})", 32)
        elif is_w(ins, dst):
            self.wr(ins, dst, f"nx_ld32(c, {addr})", 32)
        else:
            self.wr(ins, dst, f"nx_ld64(c, {addr})", 64)

    def emit_one_store(self, ins, src, addr, mn):
        name = ins.reg_name(src.reg) or ""
        if name.startswith("q"):
            self.w(f"nx_st128(c, {addr}, c->v[{int(name[1:])}]);")
        elif name[:1] == "s" and name[1:].isdigit():
            self.w(f"nx_st32(c, {addr}, *(uint32_t*)&c->v[{int(name[1:])}].fs[0]);")
        elif name[:1] == "d" and name[1:].isdigit():
            self.w(f"nx_st64(c, {addr}, *(uint64_t*)&c->v[{int(name[1:])}].fd[0]);")
        elif name[:1] == "h" and name[1:].isdigit():
            self.w(f"nx_st16(c, {addr}, c->v[{int(name[1:])}].h[0]);")
        elif name[:1] == "b" and name[1:].isdigit():
            self.w(f"nx_st8(c, {addr}, c->v[{int(name[1:])}].b[0]);")
        elif mn == "strb":
            self.w(f"nx_st8(c, {addr}, (uint8_t){self.rv(ins, src)});")
        elif mn == "strh":
            self.w(f"nx_st16(c, {addr}, (uint16_t){self.rv(ins, src)});")
        elif is_w(ins, src):
            self.w(f"nx_st32(c, {addr}, (uint32_t){self.rv(ins, src)});")
        else:
            self.w(f"nx_st64(c, {addr}, {self.rv(ins, src)});")

    def emit_probes(self, off: int):
        """Emit the probes attached to one guest instruction.

        Each probe is `{fmt, args?, limit?, if?}`: a fprintf to stderr with the
        listed C expressions, optionally guarded by an arbitrary C condition and
        capped at `limit` hits (default 200). The hit counter is per probe per
        instruction, and the emitted text names both, so probes in different
        functions never share state.
        """
        for k, pr in enumerate(self.probes.get(off, ())):
            fmt = pr["fmt"].replace('"', '\\"').replace("\n", "\\n")
            args = ", ".join(pr.get("args", ()))
            limit = int(pr.get("limit", 200))
            cond = pr.get("if")
            static = f"_pn_{off:x}_{k}"
            guard = f"{static}++ < {limit}"
            if cond:
                guard = f"({cond}) && {guard}"
            call = f'fprintf(stderr, "{fmt}"{", " + args if args else ""});'
            self.w(f"{{ static unsigned {static}; if ({guard}) {call} }}")

    def emit_insn(self, ins):
        mn = ins.mnemonic
        if mn.startswith("."):
            self.w(f'nx_unsupported(c, {ins.address:#x}ull, 0, "{mn}");')
            self.w("return;")
            return
        ops = ins.operands
        snapshot = (len(self.out), self.indent)
        try:
            self._emit(ins, mn, ops)
        except NotImplementedError:
            del self.out[snapshot[0]:]
            self.indent = snapshot[1]
            self.w(f'nx_unsupported(c, {ins.address:#x}ull, 0, "{mn}");')
            self.w("return;")
        except Exception as exc:  # keep the build going; report emitter bugs
            del self.out[snapshot[0]:]
            self.indent = snapshot[1]
            global _EMIT_ERRORS
            try:
                _EMIT_ERRORS += 1
                if _EMIT_ERRORS <= 30:
                    import sys as _sys
                    print(f"[lift] {mn} at {ins.address:#x}: {type(exc).__name__}: {exc}", file=_sys.stderr)
            except Exception:
                pass
            self.w(f'nx_unsupported(c, {ins.address:#x}ull, 0, "{mn}:error");')
            self.w("return;")

    def _emit(self, ins, mn, ops):
        if mn in ("nop", "hint", "prfm", "prfum", "isb", "yield", "sev", "sevl", "wfe", "wfi",
                  "clrex", "dc", "ic", "tlbi"):
            # wasm memory is coherent with the host CPU: cache and TLB
            # maintenance is a no-op, not an unsupported instruction.
            return
        if mn in ("dmb", "dsb"):
            self.w("__atomic_thread_fence(__ATOMIC_SEQ_CST);")
            return

        # ---------- vector / SIMD ----------
        if mn in ("ld1", "st1", "ld1r", "ld2", "ld3", "ld4", "st2", "st3", "st4"):
            self.emit_struct_ldst(ins, mn)
            return
        if mn in ("movi", "ins", "umov", "smov"):
            self.emit_simd_basic(ins, mn, ops)
            return
        if ops and mn == "mov" and (is_vec(ins, ops[0]) or (len(ops) > 1 and is_vec(ins, ops[1]))):
            self.emit_vec_mov(ins)
            return
        if ops and mn == "fmov" and is_vec(ins, ops[0]):
            self.emit_vec_fmov(ins)
            return
        if ops and (not is_vec(ins, ops[0])) and mn in ("fadd", "fsub", "fmul", "fdiv", "fmla", "fmls") and any(is_vec(ins, o) for o in ops[1:]):
            self.emit_scalar_with_lane(ins, mn)
            return
        if ops and is_vec(ins, ops[0]) and len(ops) >= 2:
            if mn in ("movi", "ins", "umov", "smov"):
                self.emit_simd_basic(ins, mn, ops)
                return
            if mn in ("ld1", "st1", "ld1r"):
                self.emit_struct_ldst(ins, mn)
                return
            if mn == "dup":
                self.emit_dup(ins)
                return
            segs = [x.strip() for x in ins.op_str.split(",")]
            di = vec_info(segs[0])
            if di is None:
                raise NotImplementedError(mn)
            n = di["lanes"]
            el = di["elem"]
            if el == "q":
                if mn == "mov":
                    si = vec_info(segs[1])
                    self.w(f"c->v[{di['n']}] = c->v[{si['n']}];")
                    return
                el, n = "b", 16
            imem = {"b": "b", "h": "h", "s": "s", "d": "d"}[el]
            fmem = {"s": "fs", "d": "fd"}.get(el)
            ctype = {"b": "uint8_t", "h": "uint16_t", "s": "uint32_t", "d": "uint64_t"}[el]
            bits = {"b": 8, "h": 16, "s": 32, "d": 64}[el]
            if mn in ("fadd", "fsub", "fmul", "fdiv") and fmem:
                a = vec_info(segs[1]); b = vec_info(segs[2])
                b_expr = f"c->v[{b['n']}].{fmem}[{b['idx']}]" if b["idx"] is not None else f"c->v[{b['n']}].{fmem}[c->nx_i]"
                op = {"fadd": "+", "fsub": "-", "fmul": "*", "fdiv": "/"}[mn]
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{fmem}[c->nx_i] = c->v[{a['n']}].{fmem}[c->nx_i] {op} {b_expr};")
                return
            if mn in ("fmla", "fmls") and fmem:
                a = vec_info(segs[1]); b = vec_info(segs[2])
                b_expr = f"c->v[{b['n']}].{fmem}[{b['idx']}]" if b["idx"] is not None else f"c->v[{b['n']}].{fmem}[c->nx_i]"
                op = "+=" if mn == "fmla" else "-="
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{fmem}[c->nx_i] {op} c->v[{a['n']}].{fmem}[c->nx_i] * {b_expr};")
                return
            if mn in ("fneg", "fabs") and fmem:
                a = vec_info(segs[1])
                expr = f"-c->v[{a['n']}].{fmem}[c->nx_i]" if mn == "fneg" else f"__builtin_fabs{'f' if el=='s' else ''}(c->v[{a['n']}].{fmem}[c->nx_i])"
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{fmem}[c->nx_i] = {expr};")
                return
            if mn in ("fmax", "fmin", "fmaxnm", "fminnm") and fmem:
                a = vec_info(segs[1]); b = vec_info(segs[2])
                fn = ("fmaxf" if mn.startswith("fmax") else "fminf") if el == "s" else ("fmax" if mn.startswith("fmax") else "fmin")
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{fmem}[c->nx_i] = {fn}(c->v[{a['n']}].{fmem}[c->nx_i], c->v[{b['n']}].{fmem}[c->nx_i]);")
                return
            if mn in ("add", "sub", "mul"):
                a = vec_info(segs[1]); b = vec_info(segs[2])
                b_expr = f"c->v[{b['n']}].{imem}[{b['idx']}]" if b["idx"] is not None else f"c->v[{b['n']}].{imem}[c->nx_i]"
                op = {"add": "+", "sub": "-", "mul": "*"}[mn]
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})(c->v[{a['n']}].{imem}[c->nx_i] {op} {b_expr});")
                return
            if mn in ("and", "orr", "eor", "bic", "orn", "eon") and ops[1].type == ARM64_OP_IMM:
                imm = ops[1].imm
                sh = ops[1].shift.value if getattr(ops[1], "shift", None) and ops[1].shift.type == ARM64_SFT_LSL else 0
                imm = (imm << sh) & ((1 << bits) - 1)
                if mn in ("bic", "orn", "eon"):
                    imm = (~imm) & ((1 << bits) - 1)
                    op = {"bic": "&", "orn": "|", "eon": "^"}[mn]
                else:
                    op = {"and": "&", "orr": "|", "eor": "^"}[mn]
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})(c->v[{di['n']}].{imem}[c->nx_i] {op} ({ctype}){imm:#x}ull);")
                return
            if mn in ("and", "orr", "eor", "bic") and len(segs) >= 3:
                a = vec_info(segs[1]); b = vec_info(segs[2])
                op = {"and": "&", "orr": "|", "eor": "^", "bic": "&~"}[mn]
                self.w(f"for (c->nx_i = 0; c->nx_i < 16; c->nx_i++) c->v[{di['n']}].b[c->nx_i] = c->v[{a['n']}].b[c->nx_i] {op} c->v[{b['n']}].b[c->nx_i];")
                return
            if mn == "mvn":
                a = vec_info(segs[1])
                self.w(f"for (c->nx_i = 0; c->nx_i < 16; c->nx_i++) c->v[{di['n']}].b[c->nx_i] = (uint8_t)~c->v[{a['n']}].b[c->nx_i];")
                return
            if mn in ("orn", "eon"):
                a = vec_info(segs[1]); b = vec_info(segs[2])
                op = "|" if mn == "orn" else "^"
                self.w(f"for (c->nx_i = 0; c->nx_i < 16; c->nx_i++) c->v[{di['n']}].b[c->nx_i] = c->v[{a['n']}].b[c->nx_i] {op} (uint8_t)~c->v[{b['n']}].b[c->nx_i];")
                return
            if mn == "neg":
                a = vec_info(segs[1])
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})(0 - c->v[{a['n']}].{imem}[c->nx_i]);")
                return
            if mn in ("cmeq", "cmgt", "cmge", "cmhi", "cmhs", "cmlt", "cmle", "cmtst"):
                a = vec_info(segs[1])
                b = vec_info(segs[2]) if len(segs) > 2 else None
                stype = {"b": "int8_t", "h": "int16_t", "s": "int32_t", "d": "int64_t"}[el]
                av = f"c->v[{a['n']}].{imem}[c->nx_i]"
                if b is None:
                    cond = {"cmeq": f"({av} == 0)", "cmgt": f"(({stype}){av} > 0)",
                            "cmge": f"(({stype}){av} >= 0)", "cmlt": f"(({stype}){av} < 0)",
                            "cmle": f"(({stype}){av} <= 0)"}.get(mn)
                    if cond is None:
                        raise NotImplementedError(mn)
                else:
                    bv = f"c->v[{b['n']}].{imem}[c->nx_i]"
                    cond = {
                        "cmeq": f"({av} == {bv})",
                        "cmgt": f"(({stype}){av} > ({stype}){bv})",
                        "cmge": f"(({stype}){av} >= ({stype}){bv})",
                        "cmhi": f"({av} > {bv})",
                        "cmhs": f"({av} >= {bv})",
                        "cmlt": f"(({stype}){bv} > ({stype}){av})",
                        "cmle": f"(({stype}){bv} >= ({stype}){av})",
                        "cmtst": f"(({av} & {bv}) != 0)",
                    }[mn]
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = {cond} ? ({ctype})-1 : 0;")
                return
            if mn in ("ushl", "sshl"):
                a = vec_info(segs[1]); b = vec_info(segs[2])
                # Only the signed low byte selects direction and distance.
                # Clamp arithmetic shifts to the sign bit and avoid C shifts
                # by the operand width, including the -128 count case.
                src = f"c->v[{a['n']}].{imem}[i]"
                count = f"c->v[{b['n']}].{imem}[i]"
                self.w("{ V128 result = {0};")
                self.w(f"  for (int i = 0; i < {n}; ++i) {{")
                self.w(f"    int shift = (int8_t){count};")
                self.w(f"    if (shift >= 0 && shift < {bits})")
                self.w(f"      result.{imem}[i] = ({ctype})((uint64_t){src} << shift);")
                if mn == "ushl":
                    self.w(f"    else if (shift < 0 && shift > -{bits})")
                    self.w(f"      result.{imem}[i] = {src} >> -shift;")
                else:
                    self.w("    else if (shift < 0)")
                    self.w(f"      result.{imem}[i] = (int{bits}_t){src} >> (-shift >= {bits} ? {bits - 1} : -shift);")
                self.w("  }")
                self.w(f"  c->v[{di['n']}] = result; }}")
                return
            if mn in ("shl", "ushr", "sshr", "usra", "ssra") and ops[2].type == ARM64_OP_IMM:
                a = vec_info(segs[1])
                sh = ops[2].imm & (bits - 1)
                stype = {"b": "int8_t", "h": "int16_t", "s": "int32_t", "d": "int64_t"}[el]
                if mn == "shl":
                    expr = f"((uint64_t)c->v[{a['n']}].{imem}[c->nx_i] << {sh})"
                elif mn in ("ushr", "usra"):
                    expr = f"(c->v[{a['n']}].{imem}[c->nx_i] >> {sh})"
                else:
                    expr = f"(uint64_t)((int64_t)({stype})c->v[{a['n']}].{imem}[c->nx_i] >> {sh})"
                if mn in ("usra", "ssra"):
                    expr = f"(c->v[{di['n']}].{imem}[c->nx_i] + {expr})"
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = ({ctype}){expr};")
                return
            if mn in ("fcvtzs", "fcvtzu", "fcvtms", "fcvtmu", "fcvtps", "fcvtpu", "fcvtas", "fcvtau", "fcvtns", "fcvtnu") and fmem:
                a = vec_info(segs[1])
                fn = {"fcvtzs": "__builtin_trunc", "fcvtzu": "__builtin_trunc",
                      "fcvtms": "__builtin_floor", "fcvtmu": "__builtin_floor",
                      "fcvtps": "__builtin_ceil", "fcvtpu": "__builtin_ceil",
                      "fcvtas": "__builtin_round", "fcvtau": "__builtin_round",
                      "fcvtns": "__builtin_rint", "fcvtnu": "__builtin_rint"}[mn]
                ctype2 = ("int32_t" if mn[-1] == "s" and el == "s" else "uint32_t" if el == "s"
                          else "int64_t" if mn[-1] == "s" else "uint64_t")
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})({ctype2}){fn}(c->v[{a['n']}].{fmem}[c->nx_i]);")
                return
            if mn == "fsqrt" and fmem:
                a = vec_info(segs[1])
                fn = "sqrtf" if el == "s" else "sqrt"
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{fmem}[c->nx_i] = {fn}(c->v[{a['n']}].{fmem}[c->nx_i]);")
                return
            if mn == "fabd" and fmem:
                a = vec_info(segs[1]); b = vec_info(segs[2])
                fn = "__builtin_fabsf" if el == "s" else "__builtin_fabs"
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{fmem}[c->nx_i] = {fn}(c->v[{a['n']}].{fmem}[c->nx_i] - c->v[{b['n']}].{fmem}[c->nx_i]);")
                return
            if mn in ("fmaxp", "fminp", "faddp") and fmem:
                a = vec_info(segs[1]); b = vec_info(segs[2])
                # Each half reduces adjacent pairs from one complete input.
                # The destination can alias both sources, e.g. a dot product.
                self.w("{ V128 result = {0};")
                for i in range(n):
                    src = a if i < n // 2 else b
                    j = (2 * i) % n
                    lanes = f"c->v[{src['n']}].{fmem}"
                    left, right = f"{lanes}[{j}]", f"{lanes}[{j + 1}]"
                    expr = f"{left} + {right}"
                    if mn != "faddp":
                        fn = mn[:-1] + ("f" if el == "s" else "")
                        expr = f"{fn}({left}, {right})"
                    self.w(f"  result.{fmem}[{i}] = {expr};")
                self.w(f"  c->v[{di['n']}] = result; }}")
                return
            if mn in ("umaxp", "smaxp", "uminp", "sminp", "umax", "smax", "umin", "smin"):
                a = vec_info(segs[1]); b = vec_info(segs[2])
                stype = {"b": "int8_t", "h": "int16_t", "s": "int32_t", "d": "int64_t"}[el]
                sgn = mn.startswith("s")
                fn = "nx_max" if "max" in mn else "nx_min"   # fallback below
                # use direct compare expressions instead of helpers
                cmp = ">" if "max" in mn else "<"
                av = f"c->v[{a['n']}].{imem}[c->nx_i]"
                bv = f"c->v[{b['n']}].{imem}[c->nx_i]"
                if sgn:
                    av, bv = f"({stype}){av}", f"({stype}){bv}"
                if mn.endswith("p"):
                    half = n // 2
                    tv = stype if sgn else ctype
                    for i in range(half):
                        self.w(f"c->v[{di['n']}].{imem}[{i}] = ({ctype})(((({tv})c->v[{a['n']}].{imem}[{2*i}] {cmp} ({tv})c->v[{a['n']}].{imem}[{2*i+1}])) ? c->v[{a['n']}].{imem}[{2*i}] : c->v[{a['n']}].{imem}[{2*i+1}]);")
                        self.w(f"c->v[{di['n']}].{imem}[{half+i}] = ({ctype})(((({tv})c->v[{b['n']}].{imem}[{2*i}] {cmp} ({tv})c->v[{b['n']}].{imem}[{2*i+1}])) ? c->v[{b['n']}].{imem}[{2*i}] : c->v[{b['n']}].{imem}[{2*i+1}]);")
                else:
                    self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})((({av} {cmp} {bv})) ? {av} : {bv});")
                return
            if mn in ("umull", "umull2", "smull", "smull2") and el in ("s", "d", "h"):
                src_el = {"d": "s", "s": "h", "h": "b"}[el]
                s_imem = src_el
                s_ctype = {"b": "uint8_t", "h": "uint16_t", "s": "uint32_t"}[src_el]
                if src_el == "s":
                    s_stype = "int32_t"
                elif src_el == "h":
                    s_stype = "int16_t"
                else:
                    s_stype = "int8_t"
                a = vec_info(segs[1]); b = vec_info(segs[2])
                off = n if mn.endswith("2") else 0
                aexpr = f"c->v[{a['n']}].{s_imem}[c->nx_i + {off}]"
                bexpr = f"c->v[{b['n']}].{s_imem}[{b['idx']}]" if b["idx"] is not None else f"c->v[{b['n']}].{s_imem}[c->nx_i + {off}]"
                cast = s_stype if mn.startswith("s") else s_ctype
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})((uint64_t)({cast}){aexpr} * (uint64_t)({cast}){bexpr});")
                return
            if mn == "uqadd":
                a = vec_info(segs[1]); b = vec_info(segs[2])
                maxv = (1 << bits) - 1
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) {{ uint64_t _s = (uint64_t)c->v[{a['n']}].{imem}[c->nx_i] + c->v[{b['n']}].{imem}[c->nx_i]; c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})(_s > {maxv}ull ? {maxv}ull : _s); }}")
                return
            if mn == "clz":
                a = vec_info(segs[1])
                if el == "s":
                    self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = nx_clz32(c->v[{a['n']}].{imem}[c->nx_i]);")
                    return
                if el == "d":
                    self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = nx_clz64(c->v[{a['n']}].{imem}[c->nx_i]);")
                    return
                adj = 32 - bits
                zero = bits
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) {{ uint32_t _v = c->v[{a['n']}].{imem}[c->nx_i]; c->v[{di['n']}].{imem}[c->nx_i] = (uint{bits}_t)(_v ? nx_clz32(_v) - {adj} : {zero}); }}")
                return
            if mn in ("movi", "mvni") and len(segs) == 2:
                imm = ops[1].imm if ops[1].type == ARM64_OP_IMM else 0
                if mn == "mvni":
                    imm = ~imm
                mask = (1 << bits) - 1
                val = imm & mask
                self.w(f"c->v[{di['n']}] = (V128){{0}};")
                for i in range(n):
                    self.w(f"c->v[{di['n']}].{imem}[{i}] = {val:#x}ull;")
                return
            if mn == "ext":
                a = vec_info(segs[1]); b = vec_info(segs[2]); imm = ops[3].imm
                # EXT concatenates two vectors of the declared width. An 8B
                # extraction crosses into the second register at byte eight.
                self.w("{ V128 result = {0};")
                self.w(f"  for (int i = 0; i < {n}; ++i) {{")
                self.w(f"    int k = i + {imm};")
                self.w(f"    result.b[i] = k < {n} ? c->v[{a['n']}].b[k] : c->v[{b['n']}].b[k - {n}];")
                self.w(f"  }} c->v[{di['n']}] = result; }}")
                return
            if mn in ("zip1", "zip2", "uzp1", "uzp2", "trn1", "trn2", "rev64"):
                # Delay writeback until every source lane has been read.
                # A short permutation also clears the upper 64 bits.
                a = vec_info(segs[1])
                b = vec_info(segs[2]) if mn != "rev64" else None
                half = n // 2
                part = int(mn.endswith("2"))
                self.w("{ V128 result = {0};")
                for i in range(n):
                    if mn == "rev64":
                        # Reverse elements within each 64-bit group, preserving
                        # the byte order inside each halfword or word.
                        src, j = a, i ^ (64 // bits - 1)
                    elif mn.startswith("uzp"):
                        src = a if i < half else b
                        j = (i % half) * 2 + part
                    else:
                        # ZIP interleaves one half of each register. TRN
                        # alternates the even or odd lanes of both registers.
                        src = a if i % 2 == 0 else b
                        j = i // 2 + half * part if mn.startswith("zip") else (i // 2) * 2 + part
                    self.w(f"  result.{imem}[{i}] = c->v[{src['n']}].{imem}[{j}];")
                self.w(f"  c->v[{di['n']}] = result; }}")
                return
            if mn in ("bsl", "bit", "bif"):
                a = vec_info(segs[1]); b = vec_info(segs[2])
                expr = {
                    "bsl": "(uint8_t)((c->nx_b0 & c->nx_b1) | (~c->nx_b0 & c->nx_b2))",
                    "bit": "(uint8_t)((c->nx_b0 & ~c->nx_b1) | (c->nx_b2 & c->nx_b1))",
                    "bif": "(uint8_t)((c->nx_b0 & c->nx_b1) | (c->nx_b2 & ~c->nx_b1))",
                }[mn]
                self.w(f"for (c->nx_i = 0; c->nx_i < 16; c->nx_i++) {{ c->nx_b0 = c->v[{di['n']}].b[c->nx_i]; c->nx_b1 = c->v[{a['n']}].b[c->nx_i]; c->nx_b2 = c->v[{b['n']}].b[c->nx_i]; c->v[{di['n']}].b[c->nx_i] = {expr}; }}")
                return
            if mn in ("scvtf", "ucvtf"):
                a = vec_info(segs[1])
                if a is None:
                    raise NotImplementedError(mn)
                signed = mn == "scvtf"
                if el == "s":
                    self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].fs[c->nx_i] = (float)(({'int32_t' if signed else 'uint32_t'})c->v[{a['n']}].s[c->nx_i]);")
                elif el == "d":
                    self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].fd[c->nx_i] = (double)(({'int64_t' if signed else 'uint64_t'})c->v[{a['n']}].d[c->nx_i]);")
                else:
                    raise NotImplementedError(mn)
                return
            if mn in ("fcmgt", "fcmge", "fcmeq", "fcmle", "fcmlt") and fmem:
                a = vec_info(segs[1]); b = vec_info(segs[2]) if len(segs) > 2 else None
                cmp = {"fcmgt": ">", "fcmge": ">=", "fcmeq": "==", "fcmle": "<=", "fcmlt": "<"}[mn]
                rhs = f"c->v[{b['n']}].{fmem}[c->nx_i]" if b and b["idx"] is None else (f"c->v[{b['n']}].{fmem}[{b['idx']}]" if b and b["idx"] is not None else "0.0")
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = (c->v[{a['n']}].{fmem}[c->nx_i] {cmp} {rhs}) ? ~0ull : 0;")
                return
            if mn == "tbl":
                # Capstone exposes each table register separately. The last
                # operand holds indices, even when the table wraps past v31.
                # Delay writeback for in-place permutations. Zero initialization
                # covers invalid indices and the upper half of an 8B result.
                first = int(ins.reg_name(ops[1].reg)[1:])
                index = int(ins.reg_name(ops[-1].reg)[1:])
                size = 16 * (len(ops) - 2)
                self.w("{ V128 result = {0};")
                self.w(f"  for (int i = 0; i < {n}; ++i) {{")
                self.w(f"    unsigned k = c->v[{index}].b[i];")
                self.w(f"    if (k < {size}) result.b[i] = c->v[({first} + (k >> 4)) & 31].b[k & 15];")
                self.w("  }")
                self.w(f"  c->v[{di['n']}] = result; }}")
                return
            if mn in ("frecps", "frsqrts") and fmem:
                a = vec_info(segs[1]); b = vec_info(segs[2])
                expr = "2.0 - a * b" if mn == "frecps" else "(3.0 - a * b) / 2.0"
                expr2 = expr.replace('a', 'c->nx_fa').replace('b', 'c->nx_fb')
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) {{ c->nx_fa = c->v[{a['n']}].{fmem}[c->nx_i]; c->nx_fb = c->v[{b['n']}].{fmem}[c->nx_i]; c->v[{di['n']}].{fmem}[c->nx_i] = ({'float' if el=='s' else 'double'})({expr2}); }}")
                return
            if mn in ("frecpe", "frsqrte") and fmem:
                a = vec_info(segs[1])
                expr = "1.0 / a" if mn == "frecpe" else "1.0 / sqrt(a)"
                expr3 = expr.replace('a', 'c->nx_fa')
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) {{ c->nx_fa = c->v[{a['n']}].{fmem}[c->nx_i]; c->v[{di['n']}].{fmem}[c->nx_i] = ({'float' if el=='s' else 'double'})({expr3}); }}")
                return
            if mn in ("shl", "shr", "sshr", "ushr"):
                a = vec_info(segs[1])
                imm = ins.operands[-1].imm if ins.operands[-1].type == ARM64_OP_IMM else 0
                cty = {"b": "uint8_t", "h": "uint16_t", "s": "uint32_t", "d": "uint64_t"}[el]
                sty = {"b": "int8_t", "h": "int16_t", "s": "int32_t", "d": "int64_t"}[el]
                if mn == "shl":
                    expr = f"({cty})(c->v[{a['n']}].{imem}[c->nx_i] << {imm})"
                elif mn == "sshr":
                    expr = f"({cty})((({sty})c->v[{a['n']}].{imem}[c->nx_i]) >> {imm})"
                else:
                    expr = f"({cty})(c->v[{a['n']}].{imem}[c->nx_i] >> {imm})"
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = {expr};")
                return
            if mn in ("addp", "addv"):
                a = vec_info(segs[1])
                if mn == "addp" and len(segs) > 2:
                    b = vec_info(segs[2])
                    half = n // 2
                    self.w("{")
                    self.indent += 1
                    for i in range(n):
                        src = a if i < half else b
                        j = (i % half) * 2
                        self.w(f"c->v[{di['n']}].{imem}[{i}] = ({ctype})(c->v[{src['n']}].{imem}[{j}] + c->v[{src['n']}].{imem}[{j+1}]);")
                    self.indent -= 1
                    self.w("}")
                    return
            if mn in ("xtn", "xtn2", "sxtl", "uxtl", "sshll", "ushll",
                      "sxtl2", "uxtl2", "sshll2", "ushll2"):
                a = vec_info(segs[1])
                if a is None:
                    raise NotImplementedError(mn)
                aim = {"b": "b", "h": "h", "s": "s", "d": "d"}[a["elem"]]
                srcbits = {"b": 8, "h": 16, "s": 32, "d": 64}[a["elem"]]
                if mn.startswith("xtn"):
                    dstim = {"h": "h", "s": "s", "d": "d"}.get(el)
                    if dstim is None or srcbits <= 8:
                        raise NotImplementedError(mn)
                    off = (n // 2) if mn == "xtn2" else 0
                    mask = (1 << (srcbits // 2)) - 1
                    self.w(f"for (c->nx_i = 0; c->nx_i < {n//2}; c->nx_i++) c->v[{di['n']}].{imem}[{off}+c->nx_i] = (uint{srcbits//2}_t)(c->v[{a['n']}].{aim}[c->nx_i] & {mask:#x}ull);")
                    return
                # n already counts destination lanes. Snapshot the source so
                # widening an overlapping register cannot overwrite unread lanes.
                # Extend signed inputs first, then shift as unsigned to avoid
                # undefined behavior for negative values and shifts beyond 31.
                shift = ops[2].imm if len(ops) > 2 and ops[2].type == ARM64_OP_IMM else 0
                offset = n if mn.endswith("2") else 0
                cast = f"int{srcbits}_t" if mn.startswith("s") else f"uint{srcbits}_t"
                self.w(f"{{ V128 source = c->v[{a['n']}];")
                self.w(f"  for (int i = 0; i < {n}; ++i)")
                self.w(f"    c->v[{di['n']}].{imem}[i] = ({ctype})((uint64_t)({cast})source.{aim}[i + {offset}] << {shift}); }}")
                return
            if mn in ("sqadd", "sqsub"):
                a = vec_info(segs[1]); b = vec_info(segs[2])
                st = "int%d_t" % bits
                sign = "+" if mn == "sqadd" else "-"
                if bits == 64:
                    lo, hi = "(-0x7fffffffffffffffll - 1)", "0x7fffffffffffffffll"
                    acc = f"__int128 _r = (__int128)({st})c->v[{a['n']}].{imem}[c->nx_i] {sign} (__int128)({st})c->v[{b['n']}].{imem}[c->nx_i];"
                    clamp = f"_r = _r > (__int128){hi} ? (__int128){hi} : _r < (__int128){lo} ? (__int128){lo} : _r;"
                    store = f"c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})(int64_t)_r;"
                else:
                    lo, hi = str(-(1 << (bits - 1))), str((1 << (bits - 1)) - 1)
                    acc = f"int64_t _r = (int64_t)({st})c->v[{a['n']}].{imem}[c->nx_i] {sign} (int64_t)({st})c->v[{b['n']}].{imem}[c->nx_i];"
                    clamp = f"_r = _r > {hi} ? {hi} : _r < {lo} ? {lo} : _r;"
                    store = f"c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})_r;"
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) {{ {acc} {clamp} {store} }}")
                return
            if mn in ("smlal", "smlal2", "umlal", "umlal2") and el in ("s", "d", "h"):
                src_el = {"d": "s", "s": "h", "h": "b"}[el]
                signed = mn.startswith("s")
                cast = ({"b": "int8_t", "h": "int16_t", "s": "int32_t"}[src_el] if signed
                        else {"b": "uint8_t", "h": "uint16_t", "s": "uint32_t"}[src_el])
                a = vec_info(segs[1]); b = vec_info(segs[2])
                off = n if mn.endswith("2") else 0
                bexpr = (f"c->v[{b['n']}].{src_el}[{b['idx']}]" if b["idx"] is not None
                         else f"c->v[{b['n']}].{src_el}[c->nx_i + {off}]")
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})((int64_t)c->v[{di['n']}].{imem}[c->nx_i] + (int64_t)({cast})c->v[{a['n']}].{src_el}[c->nx_i + {off}] * (int64_t)({cast}){bexpr});")
                return
            if mn in ("sqxtn", "sqxtn2", "sqxtun", "sqxtun2") and len(segs) == 2:
                a = vec_info(segs[1])
                if a is None:
                    raise NotImplementedError(mn)
                db = {"b": 8, "h": 16, "s": 32, "d": 64}[el]
                sb = db * 2
                dct = {8: "uint8_t", 16: "uint16_t", 32: "uint32_t", 64: "uint64_t"}[db]
                st = "int%d_t" % sb
                cnt = a["lanes"]
                off = (n // 2) if mn.endswith("2") else 0
                if mn.startswith("sqxtun"):
                    lo, hi = 0, (1 << db) - 1
                else:
                    lo, hi = -(1 << (db - 1)), (1 << (db - 1)) - 1
                self.w(f"for (c->nx_i = 0; c->nx_i < {cnt}; c->nx_i++) {{ int64_t _x = (int64_t)({st})c->v[{a['n']}].{a['elem']}[c->nx_i]; _x = _x < {lo} ? {lo} : _x > {hi} ? {hi} : _x; c->v[{di['n']}].{imem}[{off}+c->nx_i] = ({dct})_x; }}")
                return
            if mn in ("shrn", "shrn2", "sqshrn", "sqshrn2", "sqrshrn", "sqrshrn2",
                      "sqshrun", "sqshrun2", "sqrshrun", "sqrshrun2") and len(segs) >= 3 and ops[2].type == ARM64_OP_IMM:
                a = vec_info(segs[1])
                if a is None:
                    raise NotImplementedError(mn)
                sb = {"b": 8, "h": 16, "s": 32, "d": 64}[a["elem"]]
                db = sb // 2
                sh = ops[2].imm
                cnt = a["lanes"]
                off = (n // 2) if mn.endswith("2") else 0
                dct = {8: "uint8_t", 16: "uint16_t", 32: "uint32_t", 64: "uint64_t"}[db]
                ut, st = "uint%d_t" % sb, "int%d_t" % sb
                unsigned = mn.startswith("shrn") or "shrun" in mn
                rounding = mn.startswith("sqr")
                sat = mn.startswith("sq")
                self.w(f"for (c->nx_i = 0; c->nx_i < {cnt}; c->nx_i++) {{")
                self.indent += 1
                if unsigned:
                    self.w(f"uint64_t _u = (uint64_t)({ut})c->v[{a['n']}].{a['elem']}[c->nx_i];")
                    if rounding:
                        self.w(f"_u += 1ull << {sh - 1};")
                    self.w(f"_u >>= {sh};")
                    if sat:
                        self.w(f"if (_u > {(1 << db) - 1}ull) _u = {(1 << db) - 1}ull;")
                    self.w(f"c->v[{di['n']}].{imem}[{off}+c->nx_i] = ({dct})_u;")
                else:
                    self.w(f"int64_t _s = (int64_t)({st})c->v[{a['n']}].{a['elem']}[c->nx_i];")
                    if rounding:
                        self.w(f"_s += (int64_t)1 << {sh - 1};")
                    self.w(f"_s >>= {sh};")
                    if sat:
                        self.w(f"if (_s > {(1 << (db - 1)) - 1}) _s = {(1 << (db - 1)) - 1}; else if (_s < {-(1 << (db - 1))}) _s = {-(1 << (db - 1))};")
                    self.w(f"c->v[{di['n']}].{imem}[{off}+c->nx_i] = ({dct})(uint64_t)_s;")
                self.indent -= 1
                self.w("}")
                return
            if mn in ("sqdmulh", "sqrdmulh"):
                a = vec_info(segs[1]); b = vec_info(segs[2])
                st = "int%d_t" % bits
                lo, hi = -(1 << (bits - 1)), (1 << (bits - 1)) - 1
                rnd = f" + (1ll << {bits - 1})" if mn == "sqrdmulh" else ""
                if bits == 64:
                    r64 = " + ((__int128)1 << 63)" if mn == "sqrdmulh" else ""
                    self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) {{ __int128 _p = (__int128)({st})c->v[{a['n']}].{imem}[c->nx_i] * (__int128)({st})c->v[{b['n']}].{imem}[c->nx_i] * 2{r64}; _p >>= {bits}; _p = _p > (__int128)0x7fffffffffffffffll ? (__int128)0x7fffffffffffffffll : _p < (__int128)(-0x7fffffffffffffffll - 1) ? (__int128)(-0x7fffffffffffffffll - 1) : _p; c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})(int64_t)_p; }}")
                else:
                    self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) {{ int64_t _p = 2 * (int64_t)({st})c->v[{a['n']}].{imem}[c->nx_i] * (int64_t)({st})c->v[{b['n']}].{imem}[c->nx_i]{rnd}; _p >>= {bits}; _p = _p > {hi} ? {hi} : _p < {lo} ? {lo} : _p; c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})_p; }}")
                return
            if mn in ("rev32", "rev16"):
                a = vec_info(segs[1])
                if a is None:
                    raise NotImplementedError(mn)
                nbytes = n * (bits // 8)
                self.w("{")
                self.indent += 1
                if mn == "rev32":
                    for g in range(0, nbytes, 4):
                        for j in range(4):
                            self.w(f"c->v[{di['n']}].b[{g + j}] = c->v[{a['n']}].b[{g + 3 - j}];")
                else:
                    for i in range(nbytes):
                        self.w(f"c->v[{di['n']}].b[{i}] = c->v[{a['n']}].b[{(i & ~1) + (1 - (i & 1))}];")
                self.indent -= 1
                self.w("}")
                return
            if mn in ("srshr", "urshr") and ops[2].type == ARM64_OP_IMM:
                a = vec_info(segs[1])
                sh = ops[2].imm
                if mn == "srshr":
                    st = "int%d_t" % bits
                    ut = "uint%d_t" % bits
                    self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = ({ut})(((int64_t)({st})c->v[{a['n']}].{imem}[c->nx_i] + ((int64_t)1 << {sh - 1})) >> {sh});")
                else:
                    self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})((c->v[{a['n']}].{imem}[c->nx_i] + (1ull << {sh - 1})) >> {sh});")
                return
            if mn in ("sqabs", "sqneg"):
                a = vec_info(segs[1])
                st = "int%d_t" % bits
                lo, hi = -(1 << (bits - 1)), (1 << (bits - 1)) - 1
                opx = "(_x < 0 ? -_x : _x)" if mn == "sqabs" else "(-_x)"
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) {{ int64_t _x = (int64_t)({st})c->v[{a['n']}].{imem}[c->nx_i]; _x = {opx}; _x = _x > {hi} ? {hi} : _x < {lo} ? {lo} : _x; c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})_x; }}")
                return
            if mn in ("sqshl", "sqrshl") and len(segs) == 3:
                a = vec_info(segs[1])
                st = "int%d_t" % bits
                ut = "uint%d_t" % bits
                lo, hi = -(1 << (bits - 1)), (1 << (bits - 1)) - 1
                rounding = "((int64_t)1 << (_rs - 1))" if mn == "sqrshl" else "0"
                if ops[2].type == ARM64_OP_IMM:
                    sh = ops[2].imm & (bits - 1)
                    self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) {{ int64_t _r = (int64_t)({st})(({ut})c->v[{a['n']}].{imem}[c->nx_i] << {sh}); _r = _r > {hi} ? {hi} : _r < {lo} ? {lo} : _r; c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})_r; }}")
                else:
                    b = vec_info(segs[2])
                    self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) {{ int _sh = (int8_t)c->v[{b['n']}].{imem}[c->nx_i]; int64_t _r = (int64_t)({st})c->v[{a['n']}].{imem}[c->nx_i]; "
                           f"if (_sh >= 0) _r = (int64_t)({st})(({ut})_r << (_sh & {bits - 1})); "
                           f"else {{ int _rs = (-_sh) & {bits - 1}; _r = (_r + {rounding}) >> _rs; }} "
                           f"_r = _r > {hi} ? {hi} : _r < {lo} ? {lo} : _r; c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})_r; }}")
                return
            raise NotImplementedError(mn)

        if mn == "mov":
            dst, src = ops[0], ops[1]
            segs = ins.op_str.split(",")
            if is_v(ins, dst) and src.type == ARM64_OP_REG and not is_v(ins, src):
                di = vec_info(segs[0])
                if di and di["idx"] is not None:
                    lane = {"b": "b", "h": "h", "s": "s", "d": "d"}[di["elem"]]
                    self.w(f"c->v[{di['n']}].{lane}[{di['idx']}] = ({'uint8_t' if lane=='b' else 'uint16_t' if lane=='h' else 'uint32_t' if lane=='s' else 'uint64_t'}){self.rv(ins, src)};")
                    return
            if is_v(ins, dst) and is_v(ins, src):
                self.vwr(ins, dst, self.vrv(ins, src))
                return
            if not is_v(ins, dst) and is_v(ins, src):
                si = vec_info(segs[1])
                if si and si["idx"] is not None:
                    lane = {"b": "b", "h": "h", "s": "s", "d": "d"}[si["elem"]]
                    self.wr(ins, dst, f"c->v[{si['n']}].{lane}[{si['idx']}]", 32 if si["elem"] in "bhs" else 64)
                    return
            bits = self.bits_of(ins, dst)
            if src.type == ARM64_OP_FP:
                self.wr(ins, dst, f"{src.fp}", bits)
            else:
                self.wr(ins, dst, self.rv(ins, src), bits)
            return

        if mn in ("movz", "movn", "movk"):
            dst, imm = ops[0], ops[1]
            sh = 0
            for o in ops[2:]:
                if o.type == ARM64_OP_IMM:
                    sh = o.imm
                elif getattr(o, "shift", None):
                    sh = o.shift.value << 4 if o.shift.value < 4 else o.shift.value
            bits = self.bits_of(ins, dst)
            # Capstone reports the shift as an extra immediate (0x10 for lsl #16) or in op_str.
            if "lsl #" in ins.op_str:
                sh = int(ins.op_str.rsplit("lsl #", 1)[1], 0)
            val = imm.imm
            if mn == "movn":
                expr = f"(~({val:#x}ull << {sh}))"
            elif mn == "movk":
                mask = f"(~({(0xFFFF << sh):#x}ull))"
                expr = f"(({self.rv(ins, dst)} & {mask}) | (({val:#x}ull) << {sh}))"
            else:
                expr = f"(({val:#x}ull) << {sh})"
            self.wr(ins, dst, expr, bits)
            return

        if mn in ("add", "adds", "sub", "subs", "cmp", "cmn"):
            setflags = mn in ("adds", "subs", "cmp", "cmn")
            if mn in ("cmp", "cmn"):
                dst = None
                a, b = ops[0], ops[1]
                mn2 = "subs" if mn == "cmp" else "adds"
            else:
                dst = ops[0]
                a, b = ops[1], ops[2]
                mn2 = mn
            bits = self.bits_of(ins, a)
            av = self.rv(ins, a)
            if b.type == ARM64_OP_REG:
                bv = self.shifted(ins, b, bits)
            else:
                # Immediates may carry an LSL shift (e.g. "sub sp, sp, #9, lsl #12"
                # for large stack frames); ignoring it silently corrupts SP.
                imm = b.imm
                sh = getattr(b, "shift", None)
                st = getattr(sh, "type", 0) if sh else 0
                sv = getattr(sh, "value", 0) if sh else 0
                if st and st != ARM64_SFT_LSL:
                    raise NotImplementedError(f"add/sub immediate shift {st}")
                if sv:
                    imm = (imm << sv) & ((1 << bits) - 1)
                bv = f"{imm & ((1 << bits) - 1):#x}ull"
            fn = ("nx_add%d" if mn2.startswith("add") else "nx_sub%d") % bits
            expr = f"{fn}(c, {av}, {bv}, {1 if setflags else 0})"
            if dst is not None:
                self.wr(ins, dst, expr, bits)
            else:
                self.w(f"(void){expr};")
            return

        if mn in ("adc", "adcs", "sbc", "sbcs", "ngc", "ngcs"):
            setflags = mn.endswith("s")
            base = mn.rstrip("s")
            if base == "ngc":
                dst = ops[0]
                bits = self.bits_of(ins, dst)
                expr = f"nx_sbc{bits}(c, 0, {self.rv(ins, ops[1])}, {1 if setflags else 0})"
                self.wr(ins, dst, expr, bits)
                return
            dst, a, b = ops[0], ops[1], ops[2]
            bits = self.bits_of(ins, dst)
            fn = "nx_adc%d" if base == "adc" else "nx_sbc%d"
            expr = (fn % bits) + f"(c, {self.rv(ins, a)}, {self.rv(ins, b)}, {1 if setflags else 0})"
            self.wr(ins, dst, expr, bits)
            return

        if mn in ("and", "ands", "orr", "orn", "eor", "eon", "bic", "bics", "tst", "mvn"):
            setflags = mn in ("ands", "tst", "bics")
            if mn == "tst":
                dst = None; a, b = ops[0], ops[1]; opn = "and"
            elif mn == "mvn":
                dst = ops[0]; a = None; b = ops[1]; opn = "orr"
            else:
                dst, a, b = ops[0], ops[1], ops[2]; opn = mn.rstrip("s")
            bits = self.bits_of(ins, dst if dst is not None else ops[0])
            av = self.rv(ins, a) if a is not None else "0"
            if b.type == ARM64_OP_IMM:
                bv = f"{b.imm & 0xFFFFFFFFFFFFFFFF:#x}ull"
            else:
                bv = self.shifted(ins, b, bits)
            if opn == "and":
                expr = f"({av} & {bv})"
            elif opn == "orr":
                expr = f"({av} | {bv})"
            elif opn == "orn":
                expr = f"({av} | ~{bv})"
            elif opn == "eon":
                expr = f"({av} ^ ~{bv})"
            elif opn == "eor":
                expr = f"({av} ^ {bv})"
            elif opn == "bic":
                expr = f"({av} & ~{bv})"
            else:
                raise NotImplementedError(mn)
            if mn == "mvn":
                expr = f"(~{bv})"
            expr = f"nx_logic{bits}(c, {expr}, {1 if setflags else 0})"
            if dst is not None:
                self.wr(ins, dst, expr, bits)
            else:
                self.w(f"(void){expr};")
            return

        if mn in ("lsl", "lsr", "asr", "ror"):
            dst, a, b = ops[0], ops[1], ops[2]
            bits = self.bits_of(ins, dst)
            shv = self.rv(ins, b) if b.type == ARM64_OP_REG else f"{b.imm}"
            fn = {"lsl": "nx_lsl", "lsr": "nx_lsr", "asr": "nx_asr", "ror": "nx_ror"}[mn]
            self.wr(ins, dst, f"{fn}({self.rv(ins, a)}, (unsigned)({shv}), {bits})", bits)
            return

        if mn in ("ubfiz", "sbfiz"):
            dst, src, lsb, width = ops[0], ops[1], ops[2].imm, ops[3].imm
            bits = self.bits_of(ins, dst)
            v = self.rv(ins, src)
            mask = (1 << width) - 1
            if mn == "sbfiz":
                expr = f"(nx_sext({v}, {width}) << {lsb})"
            else:
                expr = f"(({v} & {mask:#x}ull) << {lsb})"
            self.wr(ins, dst, expr, bits)
            return

        if mn in ("ubfx", "sbfx"):
            dst, a, lsb, width = ops[0], ops[1], ops[2].imm, ops[3].imm
            bits = self.bits_of(ins, dst)
            v = self.rv(ins, a)
            mask = (1 << width) - 1
            expr = f"(({v} >> {lsb}) & {mask:#x}ull)"
            if mn == "sbfx":
                expr = f"nx_sext(({v} >> {lsb}), {width})"
            self.wr(ins, dst, expr, bits)
            return

        if mn in ("bfi", "bfxil"):
            dst, src, lsb, width = ops[0], ops[1], ops[2].imm, ops[3].imm
            bits = self.bits_of(ins, dst)
            # BFI inserts low source bits at dst[lsb]; BFXIL extracts
            # src[lsb +: width] into dst[0 +: width], preserving upper bits.
            mask = ((1 << width) - 1) << (lsb if mn == "bfi" else 0)
            d = self.rv(ins, dst)
            s = self.rv(ins, src)
            if mn == "bfi":
                expr = f"(({d} & ~{mask:#x}ull) | (({s} << {lsb}) & {mask:#x}ull))"
            else:
                expr = f"(({d} & ~{mask:#x}ull) | (({s} >> {lsb}) & {mask:#x}ull))"
            self.wr(ins, dst, expr, bits)
            return

        if mn == "extr":
            dst, a, b, lsb = ops[0], ops[1], ops[2], ops[3].imm
            bits = self.bits_of(ins, dst)
            # EXTR: (Rn : Rm) >> lsb  =>  (Rm >> lsb) | (Rn << (bits - lsb))
            self.wr(ins, dst, f"(({self.rv(ins, b)} >> {lsb}) | ({self.rv(ins, a)} << ({bits - lsb})))", bits)
            return

        if mn == "rbit":
            dst, src = ops[0], ops[1]
            bits = self.bits_of(ins, dst)
            fn = "nx_rbit%d" % bits
            self.wr(ins, dst, f"{fn}({self.rv(ins, src)})", bits)
            return

        if mn in ("clz", "cls"):
            dst, src = ops[0], ops[1]
            bits = self.bits_of(ins, dst)
            fn = ("nx_clz%d" if mn == "clz" else "nx_cls%d") % bits
            self.wr(ins, dst, f"{fn}({self.rv(ins, src)})", bits)
            return

        if mn in ("rev", "rev16", "rev32"):
            dst, src = ops[0], ops[1]
            bits = self.bits_of(ins, dst)
            v = self.rv(ins, src)
            if mn == "rev":
                expr = f"(uint64_t)__builtin_bswap{'64' if bits == 64 else '32'}({v})"
            elif mn == "rev16":
                if bits == 32:
                    expr = f"((uint32_t)__builtin_bswap16((uint16_t){v}) | ((uint32_t)__builtin_bswap16((uint16_t)(({v}) >> 16)) << 16))"
                else:
                    expr = " | ".join(f"((uint64_t)__builtin_bswap16((uint16_t)(({v}) >> {sh})) << {sh})" for sh in (0, 16, 32, 48))
            else:
                expr = f"(uint32_t)__builtin_bswap32({v})"
            self.wr(ins, dst, expr, bits)
            return

        if mn in ("sxtb", "sxth", "sxtw", "uxtb", "uxth", "uxtw"):
            dst, src = ops[0], ops[1]
            bits = self.bits_of(ins, dst)
            n = {"sxtb": 8, "sxth": 16, "sxtw": 32, "uxtb": 8, "uxth": 16, "uxtw": 32}[mn]
            fn = "nx_sext" if mn.startswith("s") else "nx_zext"
            self.wr(ins, dst, f"{fn}({self.rv(ins, src)}, {n})", bits)
            return

        if mn in ("smaddl", "umaddl", "smull", "umull"):
            dst = ops[0]
            a, b = ops[1], ops[2]
            add = ops[3] if mn.endswith("addl") else None
            bits = self.bits_of(ins, dst)
            signed = mn.startswith("s")
            ty = "int32_t" if signed else "uint32_t"
            prod = f"((int64_t)({ty}){self.rv(ins, a)} * (int64_t)({ty}){self.rv(ins, b)})"
            expr = f"({prod} + {self.rv(ins, add)})" if add is not None else prod
            self.wr(ins, dst, expr, bits)
            return

        if mn in ("umulh", "smulh"):
            dst, a, b = ops[0], ops[1], ops[2]
            fn = "nx_umulh64" if mn == "umulh" else "nx_smulh64"
            self.wr(ins, dst, f"{fn}({self.rv(ins, a)}, {self.rv(ins, b)})", 64)
            return

        if mn in ("mul", "madd", "msub", "mneg"):
            if mn == "mul":
                dst, a, b = ops[0], ops[1], ops[2]
                add = None
            elif mn == "mneg":
                dst, a, b = ops[0], ops[1], ops[2]
                add = None
            else:
                dst, a, b, add = ops[0], ops[1], ops[2], ops[3]
            bits = self.bits_of(ins, dst)
            prod = f"({self.rv(ins, a)} * {self.rv(ins, b)})"
            if mn == "msub":
                expr = f"({self.rv(ins, add)} - {prod})"
            elif mn == "madd":
                expr = f"({prod} + {self.rv(ins, add)})"
            elif mn == "mneg":
                expr = f"(0 - {prod})"
            else:
                expr = prod
            self.wr(ins, dst, expr, bits)
            return

        if mn in ("sdiv", "udiv"):
            dst, a, b = ops[0], ops[1], ops[2]
            bits = self.bits_of(ins, dst)
            fn = ("nx_sdiv%d" if mn == "sdiv" else "nx_udiv%d") % bits
            self.wr(ins, dst, f"{fn}({self.rv(ins, a)}, {self.rv(ins, b)})", bits)
            return

        if mn in ("neg", "negs"):
            # NEG/NEGS are aliases of SUB/SUBS with XZR, so the source operand
            # may carry a shift ("neg x10, x23, lsl #32"). Dropping it turns
            # "-(Rn << k)" into "-Rn" and silently corrupts pointer arithmetic.
            dst, a = ops[0], ops[1]
            bits = self.bits_of(ins, dst)
            self.wr(ins, dst, f"nx_sub{bits}(c, 0, {self.shifted(ins, a, bits)}, {1 if mn == 'negs' else 0})", bits)
            return

        if mn in ("csel", "csinc", "csinv", "csneg", "cset", "csetm", "cinc", "cinv", "cneg"):
            cc = (ins.cc - 1) & 0xF
            if mn in ("cset", "csetm"):
                dst = ops[0]
                bits = self.bits_of(ins, dst)
                val = "1" if mn == "cset" else ("~0ull" if bits == 64 else "0xFFFFFFFFull")
                self.wr(ins, dst, f"(nx_cond(c, {cc}) ? {val} : 0)", bits)
                return
            if mn in ("cinc", "cinv", "cneg"):
                dst, a = ops[0], ops[1]
                bits = self.bits_of(ins, dst)
                v = self.rv(ins, a)
                rhs = {"cinc": f"({v} + 1)", "cinv": f"(~{v})", "cneg": f"(0 - {v})"}[mn]
                self.wr(ins, dst, f"(nx_cond(c, {cc}) ? {rhs} : {v})", bits)
                return
            dst, a, b = ops[0], ops[1], ops[2]
            bits = self.bits_of(ins, dst)
            av, bv = self.rv(ins, a), self.rv(ins, b)
            rhs = {
                "csel": bv, "csinc": f"({bv} + 1)", "csinv": f"(~{bv})", "csneg": f"(0 - {bv})",
            }[mn]
            self.wr(ins, dst, f"(nx_cond(c, {cc}) ? {av} : {rhs})", bits)
            return

        if mn in ("cbz", "cbnz"):
            reg, target = ops[0], ops[1].imm
            bits = self.bits_of(ins, reg)
            cond = self.rv(ins, reg) if bits == 64 else f"((uint32_t){self.rv(ins, reg)})"
            self.emit_branch(ins, target, f"({cond}) == 0" if mn == "cbz" else f"({cond}) != 0")
            return

        if mn in ("tbz", "tbnz"):
            reg, bit, target = ops[0], ops[1].imm, ops[2].imm
            v = self.rv(ins, reg)
            cond = f"(({v} >> {bit}) & 1)"
            self.emit_branch(ins, target, f"{cond} == 0" if mn == "tbz" else f"{cond} != 0")
            return

        if mn == "b":
            self.emit_branch(ins, ops[0].imm)
            return

        if mn.startswith("b."):
            cc = (ins.cc - 1) & 0xF
            self.emit_branch(ins, ops[0].imm, f"nx_cond(c, {cc})")
            return

        if mn == "bl":
            self.set_pc(ins.address)
            self.w(f"nx_tick(c, {self.base + ins.address:#x}ull);")
            self.w(f"c->x[30] = {self.base + ins.address + 4:#x}ull;")
            self.w(f"c->nx_next = {self.base + ops[0].imm:#x}ull; nx_dispatch(c);")
            return

        if mn == "blr":
            self.set_pc(ins.address)
            self.w(f"nx_tick(c, {self.base + ins.address:#x}ull);")
            self.w(f"c->x[30] = {self.base + ins.address + 4:#x}ull;")
            self.w(f"c->nx_next = {self.rv(ins, ops[0])}; nx_dispatch(c);")
            return

        if mn == "br":
            self.set_pc(ins.address)
            t = self.rv(ins, ops[0])
            if self.all_labels:
                self.w(f"switch ({t}) {{")
                self.indent += 1
                for a in sorted(self.block_starts):
                    self.w(f"case {self.base + a:#x}ull: goto L_{a:x};")
                self.w(f"default: c->nx_next = {t}; __attribute__((musttail)) return nx_dispatch(c);")
                self.indent -= 1
                self.w("}")
                self.w("return;")
            else:
                self.w(f"c->nx_next = {t}; __attribute__((musttail)) return nx_dispatch(c);")
            self.terminated = True
            return

        if mn == "ret":
            self.w("return;")
            self.terminated = True
            return

        if mn in ("adr", "adrp"):
            dst, imm = ops[0], ops[1].imm
            self.wr(ins, dst, f"{self.base + imm:#x}ull", 64)
            return

        if mn == "svc":
            self.set_pc(ins.address)
            self.w(f"nx_svc(c, {ops[0].imm});")
            return

        if mn in ("brk", "hlt"):
            self.set_pc(ins.address)
            self.w(f"nx_break(c, {ops[0].imm if ops else 0});")
            return

        if mn in ("mrs", "msr"):
            self.emit_sysreg(ins, mn)
            return

        if mn.startswith("ld") or mn.startswith("st"):
            self.emit_ld_st(ins, mn, ops)
            return

        if mn in ("udf", ".byte"):
            self.w(f'nx_unsupported(c, {ins.address:#x}ull, 0, "udf");')
            self.w("return;")
            return

        # ---------- scalar FP ----------
        if mn in ("fadd", "fsub", "fmul", "fdiv"):
            dst = ops[0]
            name = ins.reg_name(dst.reg)
            a, b = self.rv(ins, ops[1]), self.rv(ins, ops[2])
            op = {"fadd": "+", "fsub": "-", "fmul": "*", "fdiv": "/"}[mn]
            self.w(f"c->v[{int(name[1:])}].{'fs' if name[0]=='s' else 'fd'}[0] = ({a} {op} {b});")
            return

        if mn in ("fabs", "fneg", "fsqrt"):
            dst = ops[0]
            name = ins.reg_name(dst.reg)
            a = self.rv(ins, ops[1])
            fn = {"fabs": "__builtin_fabsf" if name[0] == 's' else "__builtin_fabs",
                  "fneg": "-",
                  "fsqrt": "__builtin_sqrtf" if name[0] == 's' else "__builtin_sqrt"}[mn]
            if fn == "-":
                expr = f"(-{a})"
            else:
                expr = f"{fn}({a})"
            self.w(f"c->v[{int(name[1:])}].{'fs' if name[0]=='s' else 'fd'}[0] = {expr};")
            return

        if mn in ("fabd",):
            dst = ops[0]
            name = ins.reg_name(dst.reg)
            a, b = self.fval(ins, ops[1]), self.fval(ins, ops[2])
            fn = "__builtin_fabsf" if name[0] == "s" else "__builtin_fabs"
            self.w(f"c->v[{int(name[1:])}].{'fs' if name[0]=='s' else 'fd'}[0] = {fn}({a} - {b});")
            return

        if mn in ("faddp", "fmaxp", "fminp"):
            dst = ops[0]
            name = ins.reg_name(dst.reg) or ""
            if name[:1] not in "sd":
                raise NotImplementedError(mn)
            lane = "fs" if name[0] == "s" else "fd"
            a = f"c->v[{int(name[1:])}].{lane}[0]"
            segs = [x.strip() for x in ins.op_str.split(",")]
            ai = vec_info(segs[1])
            if ai is None:
                raise NotImplementedError(mn)
            if len(segs) == 2:
                av, bv = f"c->v[{ai['n']}].{lane}[0]", f"c->v[{ai['n']}].{lane}[1]"
            else:
                bi = vec_info(segs[2])
                av = f"c->v[{ai['n']}].{lane}[{ai['idx'] or 0}]"
                bv = f"c->v[{bi['n']}].{lane}[{bi['idx'] or 0}]"
            if mn == "faddp":
                expr = f"({av} + {bv})"
            else:
                fn = ("fmaxf" if mn == "fmaxp" else "fminf") if name[0] == "s" else ("fmax" if mn == "fmaxp" else "fmin")
                expr = f"{fn}({av}, {bv})"
            self.w(f"{a} = {expr};")
            return

        # ---------- scalar SIMD (s/d registers) ----------
        if mn in ("ushr", "sshr", "usra", "ssra", "shl", "sri", "sli") and len(ops) == 3 and ops[2].type == ARM64_OP_IMM:
            dn = ins.reg_name(ops[0].reg) or ""
            if dn[:1] not in "sd":
                raise NotImplementedError(mn)
            ebits = 32 if dn[0] == "s" else 64
            im = "s" if dn[0] == "s" else "d"
            uty = "uint32_t" if ebits == 32 else "uint64_t"
            sty = "int32_t" if ebits == 32 else "int64_t"
            d = int(dn[1:])
            sn = ins.reg_name(ops[1].reg) or ""
            s = int(sn[1:])
            sh = ops[2].imm & (ebits - 1)
            sv = f"c->v[{s}].{im}[0]"
            if mn == "shl":
                expr = f"({uty})({sv} << {sh})"
            elif mn in ("ushr", "usra"):
                expr = f"({sv} >> {sh})"
            elif mn in ("sshr", "ssra"):
                expr = f"({uty})(({sty}){sv} >> {sh})"
            elif mn == "sri":
                expr = f"((c->v[{d}].{im}[0] & {(1 << sh) - 1:#x}ull) | ({sv} >> {sh}))"
            else:  # sli
                expr = f"((c->v[{d}].{im}[0] & {(1 << sh) - 1:#x}ull) | (({uty}){sv} << {sh}))"
            if mn in ("usra", "ssra"):
                expr = f"(c->v[{d}].{im}[0] + {expr})"
            self.w(f"c->v[{d}].{im}[0] = ({uty})({expr});")
            return

        if mn in ("shrn", "sqshrn", "sqrshrn", "sqshrun", "sqrshrun") and len(ops) == 3 and ops[2].type == ARM64_OP_IMM:
            dn = ins.reg_name(ops[0].reg) or ""
            sn = ins.reg_name(ops[1].reg) or ""
            if dn[:1] not in "bhsd" or sn[:1] not in "sd":
                raise NotImplementedError(mn)
            db = {"b": 8, "h": 16, "s": 32, "d": 64}[dn[0]]
            sb = 32 if sn[0] == "s" else 64
            dm, sm = dn[0], sn[0]
            d = int(dn[1:]); s = int(sn[1:])
            sh = ops[2].imm
            ut, st = "uint%d_t" % sb, "int%d_t" % sb
            unsigned = mn.startswith("shrn") or "shrun" in mn
            rounding = mn.startswith("sqr")
            sat = mn.startswith("sq")
            sv = f"c->v[{s}].{sm}[0]"
            if unsigned:
                expr = f"(uint64_t)({ut}){sv}"
                if rounding:
                    expr = f"({expr} + (1ull << {sh - 1}))"
                expr = f"({expr} >> {sh})"
                if sat:
                    expr = f"({expr} > {(1 << db) - 1}ull ? {(1 << db) - 1}ull : {expr})"
            else:
                expr = f"(int64_t)({st}){sv}"
                if rounding:
                    expr = f"({expr} + ((int64_t)1 << {sh - 1}))"
                expr = f"({expr} >> {sh})"
                if sat:
                    expr = f"({expr} > {(1 << (db - 1)) - 1} ? {(1 << (db - 1)) - 1} : {expr} < {-(1 << (db - 1))} ? {-(1 << (db - 1))} : {expr})"
            self.w(f"c->v[{d}].{dm}[0] = (uint{db}_t)({expr});")
            return

        if mn in ("sqxtn", "sqxtun") and len(ops) == 2:
            dn = ins.reg_name(ops[0].reg) or ""
            sn = ins.reg_name(ops[1].reg) or ""
            if dn[:1] not in "bhsd" or sn[:1] not in "bhsd":
                raise NotImplementedError(mn)
            db = {"b": 8, "h": 16, "s": 32, "d": 64}[dn[0]]
            sb = {"b": 8, "h": 16, "s": 32, "d": 64}[sn[0]]
            st = "int%d_t" % sb
            if mn == "sqxtun":
                lo, hi = 0, (1 << db) - 1
            else:
                lo, hi = -(1 << (db - 1)), (1 << (db - 1)) - 1
            d, s = int(dn[1:]), int(sn[1:])
            self.w(f"{{ int64_t _x = (int64_t)({st})c->v[{s}].{sn[0]}[0]; _x = _x < {lo} ? {lo} : _x > {hi} ? {hi} : _x; c->v[{d}].{dn[0]}[0] = (uint{db}_t)_x; }}")
            return

        if mn in ("sqadd", "sqsub") and ops and (ins.reg_name(ops[0].reg) or "")[:1] in "sd":
            dn = ins.reg_name(ops[0].reg) or ""
            sn = ins.reg_name(ops[1].reg) or ""
            tn = ins.reg_name(ops[2].reg) or ""
            if sn[:1] not in "sd" or tn[:1] not in "sd":
                raise NotImplementedError(mn)
            ebits = 32 if dn[0] == "s" else 64
            st = "int%d_t" % ebits
            ut = "uint%d_t" % ebits
            sign = "+" if mn == "sqadd" else "-"
            d = int(dn[1:]); s = int(sn[1:]); t = int(tn[1:])
            if ebits == 64:
                self.w(f"{{ __int128 _r = (__int128)({st})c->v[{s}].{dn[0]}[0] {sign} (__int128)({st})c->v[{t}].{dn[0]}[0]; "
                       f"_r = _r > (__int128)0x7fffffffffffffffll ? (__int128)0x7fffffffffffffffll : "
                       f"_r < (__int128)(-0x7fffffffffffffffll - 1) ? (__int128)(-0x7fffffffffffffffll - 1) : _r; "
                       f"c->v[{d}].{dn[0]}[0] = ({ut})(int64_t)_r; }}")
            else:
                lo, hi = -(1 << (ebits - 1)), (1 << (ebits - 1)) - 1
                self.w(f"{{ int64_t _r = (int64_t)({st})c->v[{s}].{dn[0]}[0] {sign} (int64_t)({st})c->v[{t}].{dn[0]}[0]; "
                       f"_r = _r > {hi} ? {hi} : _r < {lo} ? {lo} : _r; c->v[{d}].{dn[0]}[0] = ({ut})_r; }}")
            return

        if mn in ("saddlv", "uaddlv", "smaxv", "umaxv", "sminv", "uminv"):
            dn = ins.reg_name(ops[0].reg) or ""
            segs = [x.strip() for x in ins.op_str.split(",")]
            a = vec_info(segs[1])
            if a is None or dn[:1] not in "bhsd":
                raise NotImplementedError(mn)
            im = a["elem"]
            bits = {"b": 8, "h": 16, "s": 32, "d": 64}[im]
            cnt = a["lanes"]
            if mn.endswith("lv"):
                st = "int%d_t" % bits if mn.startswith("s") else "uint%d_t" % bits
                terms = " + ".join(f"(int64_t)({st})c->v[{a['n']}].{im}[{i}]" for i in range(cnt)) if mn.startswith("s") else \
                        " + ".join(f"(uint64_t)c->v[{a['n']}].{im}[{i}]" for i in range(cnt))
                ct = "int64_t" if mn.startswith("s") else "uint64_t"
                self.w(f"c->v[{int(dn[1:])}].{dn[0]}[0] = (uint{64 if dn[0] == 'd' else 32}_t)(({ct})({terms}));")
            else:
                st = "int%d_t" % bits if mn.startswith("s") else "uint%d_t" % bits
                cmp = ">" if "max" in mn else "<"
                d = int(dn[1:])
                self.w(f"{{ {st} _m = ({st})c->v[{a['n']}].{im}[0]; for (int _i = 1; _i < {cnt}; _i++) "
                       f"if (({st})c->v[{a['n']}].{im}[_i] {cmp} _m) _m = ({st})c->v[{a['n']}].{im}[_i]; "
                       f"c->v[{d}].{dn[0]}[0] = (uint{bits}_t)_m; }}")
            return

        if mn in ("sqshl", "sqrshl") and len(ops) == 3 and (ins.reg_name(ops[0].reg) or "")[:1] in "sd":
            dn = ins.reg_name(ops[0].reg) or ""
            sn = ins.reg_name(ops[1].reg) or ""
            tn = ins.reg_name(ops[2].reg) or ""
            ebits = 32 if dn[0] == "s" else 64
            st = "int%d_t" % ebits
            ut = "uint%d_t" % ebits
            lo, hi = -(1 << (ebits - 1)), (1 << (ebits - 1)) - 1
            d, s, t = int(dn[1:]), int(sn[1:]), int(tn[1:])
            rounding_add = "((_r + ((int64_t)1 << (_rs - 1))))" if mn == "sqrshl" else "_r"
            self.w(f"{{ int _sh = (int8_t)c->v[{t}].{dn[0]}[0]; int64_t _r = (int64_t)({st})c->v[{s}].{dn[0]}[0]; "
                   f"if (_sh >= 0) _r = (int64_t)({st})(({ut})_r << (_sh & {ebits - 1})); "
                   f"else {{ int _rs = (-_sh) & {ebits - 1}; _r = ({rounding_add}) >> _rs; }} "
                   f"_r = _r > {hi} ? {hi} : _r < {lo} ? {lo} : _r; c->v[{d}].{dn[0]}[0] = ({ut})_r; }}")
            return

        if mn in ("sqdmulh", "sqrdmulh") and ops and (ins.reg_name(ops[0].reg) or "")[:1] in "sd":
            dn = ins.reg_name(ops[0].reg) or ""
            sn = ins.reg_name(ops[1].reg) or ""
            tn = ins.reg_name(ops[2].reg) or ""
            ebits = 32 if dn[0] == "s" else 64
            st = "int%d_t" % ebits
            ut = "uint%d_t" % ebits
            lo, hi = -(1 << (ebits - 1)), (1 << (ebits - 1)) - 1
            d, s, t = int(dn[1:]), int(sn[1:]), int(tn[1:])
            if ebits == 64:
                r64 = " + ((__int128)1 << 63)" if mn == "sqrdmulh" else ""
                self.w(f"{{ __int128 _p = (__int128)({st})c->v[{s}].d[0] * (__int128)({st})c->v[{t}].d[0] * 2{r64}; "
                       f"_p >>= 64; _p = _p > (__int128)0x7fffffffffffffffll ? (__int128)0x7fffffffffffffffll : _p < (__int128)(-0x7fffffffffffffffll - 1) ? (__int128)(-0x7fffffffffffffffll - 1) : _p; "
                       f"c->v[{d}].d[0] = (uint64_t)(int64_t)_p; }}")
            else:
                rnd = f" + (1ll << {ebits - 1})" if mn == "sqrdmulh" else ""
                self.w(f"{{ int64_t _p = 2 * (int64_t)({st})c->v[{s}].{dn[0]}[0] * (int64_t)({st})c->v[{t}].{dn[0]}[0]{rnd}; "
                       f"_p >>= {ebits}; _p = _p > {hi} ? {hi} : _p < {lo} ? {lo} : _p; c->v[{d}].{dn[0]}[0] = ({ut})_p; }}")
            return

        if mn == "bfc":
            dst, lsb, width = ops[0], ops[1].imm, ops[2].imm
            bits = self.bits_of(ins, dst)
            mask = ((1 << width) - 1) << lsb
            self.wr(ins, dst, f"({self.rv(ins, dst)} & ~{mask:#x}ull)", bits)
            return

        if mn in ("umaddl", "umsubl", "smaddl", "smsubl"):
            dst, a, b, acc = ops[0], ops[1], ops[2], ops[3]
            bits = self.bits_of(ins, dst)
            signed = mn.startswith("s")
            cast = "int32_t" if signed else "uint32_t"
            prod = f"(int64_t)({cast}){self.rv(ins, a)} * (int64_t)({cast}){self.rv(ins, b)}"
            op = "+" if mn.endswith("addl") else "-"
            self.wr(ins, dst, f"((int64_t){self.rv(ins, acc)} {op} {prod})", bits)
            return

        if mn in ("addv",):
            dn = ins.reg_name(ops[0].reg) or ""
            segs = [x.strip() for x in ins.op_str.split(",")]
            a = vec_info(segs[1])
            if a is None or dn[:1] not in "bhsd":
                raise NotImplementedError(mn)
            acc = " + ".join(f"c->v[{a['n']}].{a['elem']}[{i}]" for i in range(a["lanes"]))
            dct = {"b": "uint8_t", "h": "uint16_t", "s": "uint32_t", "d": "uint64_t"}[a["elem"]]
            self.w(f"c->v[{int(dn[1:])}].{a['elem']}[0] = ({dct})(uint64_t)({acc});")
            return

        if mn in ("addp",) and ops and (ins.reg_name(ops[0].reg) or "")[:1] in "bhsd":
            dn = ins.reg_name(ops[0].reg) or ""
            segs = [x.strip() for x in ins.op_str.split(",")]
            a = vec_info(segs[1])
            if a is None:
                raise NotImplementedError(mn)
            im = a["elem"]
            dct = {"b": "uint8_t", "h": "uint16_t", "s": "uint32_t", "d": "uint64_t"}[im]
            self.w(f"c->v[{int(dn[1:])}].{im}[0] = ({dct})(uint64_t)c->v[{a['n']}].{im}[0] + c->v[{a['n']}].{im}[1];")
            return

        if mn in ("cmeq", "cmgt", "cmge", "cmhi", "cmhs", "cmlt", "cmle", "cmtst") and ops and (ins.reg_name(ops[0].reg) or "")[:1] in "sd":
            dn = ins.reg_name(ops[0].reg) or ""
            ebits = 32 if dn[0] == "s" else 64
            im = "s" if dn[0] == "s" else "d"
            sty = "int32_t" if ebits == 32 else "int64_t"
            d = int(dn[1:])

            def scalar_src(op):
                # Capstone prints scalar vector registers as "d3"/"s5";
                # indexed forms keep "v3.d[0]".
                nm = ins.reg_name(op.reg) if op.type == ARM64_OP_REG else ""
                if nm[:1] in ("s", "d") and nm[1:].isdigit():
                    return f"c->v[{int(nm[1:])}].{nm[0]}[0]"
                if nm[:1] == "v":
                    vm = _VEC.search(f"{nm}" + (f"[{op.vector_index}]" if getattr(op, "vector_index", -1) >= 0 else ""))
                    if vm:
                        idx = getattr(op, "vector_index", -1)
                        lane = vm.group(3)
                        return f"c->v[{int(vm.group(1))}].{lane}[{idx if idx >= 0 else 0}]"
                return None

            av = scalar_src(ops[1])
            if av is None:
                raise NotImplementedError(mn)
            if len(ops) > 2:
                bv = scalar_src(ops[2])
                if bv is None and ops[2].type == ARM64_OP_IMM:
                    bv = f"{ops[2].imm & 0xFFFFFFFFFFFFFFFF:#x}ull"
                if bv is None:
                    raise NotImplementedError(mn)
                cond = {
                    "cmeq": f"({av} == {bv})",
                    "cmgt": f"(({sty}){av} > ({sty}){bv})",
                    "cmge": f"(({sty}){av} >= ({sty}){bv})",
                    "cmhi": f"({av} > {bv})",
                    "cmhs": f"({av} >= {bv})",
                    "cmlt": f"(({sty}){bv} > ({sty}){av})",
                    "cmle": f"(({sty}){bv} >= ({sty}){av})",
                    "cmtst": f"(({av} & {bv}) != 0)",
                }[mn]
            else:
                cond = {"cmeq": f"({av} == 0)", "cmgt": f"(({sty}){av} > 0)",
                        "cmge": f"(({sty}){av} >= 0)", "cmlt": f"(({sty}){av} < 0)",
                        "cmle": f"(({sty}){av} <= 0)"}[mn]
            self.w(f"c->v[{d}].{im}[0] = ({cond}) ? ~0ull : 0;")
            return

        if mn in ("fmov",):
            self.emit_fmov(ins, ops)
            return

        if mn in ("fcmp", "fcmpe"):
            a = self.fval(ins, ops[0])
            b = self.fval(ins, ops[1]) if len(ops) > 1 else "0.0"
            self.w(f"nx_fcmp(c, (double){a}, (double){b});")
            return

        if mn in ("fccmp", "fccmpe"):
            cc = (ins.cc - 1) & 0xF
            a = self.fval(ins, ops[0])
            b = self.fval(ins, ops[1])
            nzcv = ops[2].imm & 0xF
            self.w(f"if (nx_cond(c, {cc})) nx_fcmp(c, (double){a}, (double){b}); else c->nzcv = {nzcv};")
            return

        if mn in ("ccmp", "ccmn"):
            cc = (ins.cc - 1) & 0xF
            a, b = ops[0], ops[1]
            bits = self.bits_of(ins, a)
            av = self.fval(ins, a)
            bv = self.fval(ins, b)
            nzcv = ops[2].imm & 0xF
            fn = ("nx_add%d" if mn == "ccmn" else "nx_sub%d") % bits
            self.w(f"if (nx_cond(c, {cc})) (void){fn}(c, {av}, {bv}, 1); else c->nzcv = {nzcv};")
            return

        if mn == "fnmul":
            dst, a, b = ops[0], ops[1], ops[2]
            dn = ins.reg_name(dst.reg)
            lane = "fs" if dn[0] == "s" else "fd"
            self.w(f"c->v[{int(dn[1:])}].{lane}[0] = -(c->v[{int(ins.reg_name(a.reg)[1:])}].{lane}[0] * c->v[{int(ins.reg_name(b.reg)[1:])}].{lane}[0]);")
            return

        if mn in ("scvtf", "ucvtf"):
            dst, src = ops[0], ops[1]
            dn, sn = ins.reg_name(dst.reg), ins.reg_name(src.reg)
            # Scalar SIMD sources contain integer bits, not an FP value.
            bits = 32 if sn[0] in ("s", "w") else 64
            raw = (f"c->v[{int(sn[1:])}].{'s' if bits == 32 else 'd'}[0]"
                   if sn[0] in ("s", "d") else self.rv(ins, src))
            ty = ("int%d_t" if mn == "scvtf" else "uint%d_t") % bits
            value = f"({'float' if dn[0] == 's' else 'double'})(({ty}){raw})"
            if len(ops) > 2:
                value = f"__builtin_ldexp{'f' if dn[0] == 's' else ''}({value}, -{ops[2].imm})"
            self.w("c->nx_t = (V128){0};")
            self.w(f"c->nx_t.{'fs' if dn[0] == 's' else 'fd'}[0] = {value};")
            self.w(f"c->v[{int(dn[1:])}] = c->nx_t;")
            return

        if mn in ("fcvtzs", "fcvtzu", "fcvtms", "fcvtmu", "fcvtps", "fcvtpu",
                  "fcvtas", "fcvtau", "fcvtns", "fcvtnu"):
            dst, src = ops[0], ops[1]
            dn = ins.reg_name(dst.reg)
            bits = 32 if dn[0] in ("s", "w") else 64
            mode = {"z": 0, "m": 1, "p": 2, "a": 3, "n": 4}[mn[4]]
            value = self.rv(ins, src)
            if len(ops) > 2:
                value = f"__builtin_ldexp({value}, {ops[2].imm})"
            result = f"nx_fp_to_int({value}, {bits}, {int(mn[-1] == 's')}, {mode})"
            if dn[0] in ("s", "d"):
                # FCVT writes an integer bit pattern to SIMD, not a rounded FP.
                self.w("c->nx_t = (V128){0};")
                self.w(f"c->nx_t.{'s' if bits == 32 else 'd'}[0] = {result};")
                self.w(f"c->v[{int(dn[1:])}] = c->nx_t;")
            else:
                self.wr(ins, dst, result, bits)
            return

        if mn in ("frinta", "frintn", "frintp", "frintm", "frintz", "frintx"):
            dst, src = ops[0], ops[1]
            dn = ins.reg_name(dst.reg)
            fn = {"frinta": "__builtin_round", "frintn": "__builtin_rint", "frintp": "__builtin_ceil",
                  "frintm": "__builtin_floor", "frintz": "__builtin_trunc", "frintx": "__builtin_rint"}[mn]
            self.w(f"c->v[{int(dn[1:])}].{'fs' if dn[0]=='s' else 'fd'}[0] = {fn}({self.rv(ins, src)});")
            return

        if mn == "fcvt":
            dst, src = ops[0], ops[1]
            dn, sn = ins.reg_name(dst.reg), ins.reg_name(src.reg)
            if dn[0] == "s":
                self.w(f"c->v[{int(dn[1:])}].fs[0] = (float)c->v[{int(sn[1:])}].fd[0];")
            else:
                self.w(f"c->v[{int(dn[1:])}].fd[0] = (double)c->v[{int(sn[1:])}].fs[0];")
            return

        if mn in ("fmin", "fmax", "fminnm", "fmaxnm"):
            dst = ops[0]
            dn = ins.reg_name(dst.reg)
            a, b = self.rv(ins, ops[1]), self.rv(ins, ops[2])
            lane = "fs" if dn[0] == "s" else "fd"
            fn = ("fminf" if mn.startswith("fmin") else "fmaxf") if dn[0] == "s" else ("fmin" if mn.startswith("fmin") else "fmax")
            self.w(f"c->v[{int(dn[1:])}].{lane}[0] = {fn}({a}, {b});")
            return

        if mn == "fcsel":
            dst, a, b = ops[0], ops[1], ops[2]
            dn = ins.reg_name(dst.reg)
            cc = (ins.cc - 1) & 0xF
            self.w(f"c->v[{int(dn[1:])}].{'fs' if dn[0]=='s' else 'fd'}[0] = nx_cond(c, {cc}) ? {self.rv(ins, a)} : {self.rv(ins, b)};")
            return

        # ---------- basic SIMD ----------
        if mn in ("ldr", "str") and is_v(ins, ops[0]):
            raise NotImplementedError(mn)

        if mn in ("add", "sub", "and", "orr", "eor") and is_v(ins, ops[0]):
            raise NotImplementedError("vector " + mn)

        if mn in ("dup", "movi", "mov", "ins", "umov", "smov"):
            self.emit_simd_basic(ins, mn, ops)
            return

        raise NotImplementedError(mn)

    def emit_fmov(self, ins, ops):
        dst, src = ops[0], ops[1]
        dn = ins.reg_name(dst.reg) or ""
        if src.type == ARM64_OP_FP:
            self.w(f"c->v[{int(dn[1:])}].{'fs' if dn[0]=='s' else 'fd'}[0] = {src.fp};")
            return
        sn = ins.reg_name(src.reg) or ""
        if dn[0] in "sd" and sn in ("xzr", "wzr"):
            self.w(f"c->v[{int(dn[1:])}].{'fs' if dn[0]=='s' else 'fd'}[0] = 0;")
            return
        if dn[0] in "xw" and sn[0] in "sd":
            fn = "nx_fmov_s_to_w" if sn[0] == "s" else "nx_fmov_d_to_x"
            lane = "fs" if sn[0] == "s" else "fd"
            bits = 32 if sn[0] == "s" else 64
            self.wr(ins, dst, f"{fn}(c->v[{int(sn[1:])}].{lane}[0])", bits)
            return
        if dn[0] in "sd" and sn[0] in "xw":
            fn = "nx_fmov_w_to_s" if dn[0] == "s" else "nx_fmov_x_to_d"
            lane = "fs" if dn[0] == "s" else "fd"
            self.w(f"c->v[{int(dn[1:])}].{lane}[0] = {fn}({self.rv(ins, src)});")
            return
        if dn[0] in "sd" and sn[0] in "sd":
            self.w(f"c->v[{int(dn[1:])}].{'fs' if dn[0]=='s' else 'fd'}[0] = c->v[{int(sn[1:])}].{'fs' if sn[0]=='s' else 'fd'}[0];")
            return
        if dn[0] in "xw" and sn[0] in "xw":
            self.wr(ins, dst, self.rv(ins, src), 64 if dn[0] == "x" else 32)
            return
        raise NotImplementedError("fmov")



    def emit_vec_mov(self, ins):
        segs = [x.strip() for x in ins.op_str.split(",")]
        di = vec_info(segs[0])
        si = vec_info(segs[1]) if len(segs) > 1 else None
        if di and si:
            el = di["elem"]
            imem = {"b": "b", "h": "h", "s": "s", "d": "d"}
            cmap = {"b": "uint8_t", "h": "uint16_t", "s": "uint32_t", "d": "uint64_t"}
            # Indexed destination lane: copy only that lane, preserving the
            # lane number and the source element width (mov vD.s[3], vN.s[1]).
            if di["idx"] is not None:
                se = si["elem"]
                if si["idx"] is not None:
                    src = f"c->v[{si['n']}].{imem[se]}[{si['idx']}]"
                else:
                    src = f"c->v[{si['n']}].{imem[el]}[{di['idx']}]"
                self.w(f"c->v[{di['n']}].{imem[el]}[{di['idx']}] = ({cmap[el]}){src};")
                return
            if si["idx"] is not None:
                se = si["elem"]
                src = f"({cmap[el]})c->v[{si['n']}].{imem[se]}[{si['idx']}]"
                self.w(f"for (c->nx_i = 0; c->nx_i < {di['lanes']}; c->nx_i++) c->v[{di['n']}].{imem[el]}[c->nx_i] = {src};")
                return
            self.w(f"c->v[{di['n']}] = c->v[{si['n']}];")
            return
        if di and di["idx"] is not None:
            src = ins.operands[1]
            sname = ins.reg_name(src.reg) or ""
            el = di["elem"]
            imem = {"b": "b", "h": "h", "s": "s", "d": "d"}[el]
            self.w(f"c->v[{di['n']}].{imem}[{di['idx']}] = ({'uint32_t' if el=='s' else 'uint64_t' if el=='d' else 'uint16_t' if el=='h' else 'uint8_t'}){self.rv(ins, src)};")
            return
        if si and si["idx"] is not None:
            dst = ins.operands[0]
            dn = ins.reg_name(dst.reg) or ""
            el = si["elem"]
            imem = {"b": "b", "h": "h", "s": "s", "d": "d"}[el]
            if dn[:1] in "sd":
                fmem = "fs" if dn[0] == "s" else "fd"
                self.w(f"c->v[{int(dn[1:])}].{fmem}[0] = c->v[{si['n']}].{fmem}[{si['idx']}];")
                return
            self.wr(ins, dst, f"c->v[{si['n']}].{imem}[{si['idx']}]", 32 if el in "bhs" else 64)
            return
        raise NotImplementedError("vec mov")

    def emit_vec_fmov(self, ins):
        segs = [x.strip() for x in ins.op_str.split(",")]
        di = vec_info(segs[0])
        if di is None:
            raise NotImplementedError("fmov vec")
        el = di["elem"]
        fmem = {"s": "fs", "d": "fd"}.get(el)
        if fmem is None:
            raise NotImplementedError("fmov vec")
        src = ins.operands[1]
        if src.type == ARM64_OP_FP:
            val = repr(float(src.fp))
        elif is_vec(ins, src):
            si = vec_info(segs[1])
            val = f"c->v[{si['n']}].{fmem}[{si['idx'] or 0}]"
        else:
            val = f"({ 'float' if el=='s' else 'double'}){self.rv(ins, src)}"
        self.w(f"for (c->nx_i = 0; c->nx_i < {di['lanes']}; c->nx_i++) c->v[{di['n']}].{fmem}[c->nx_i] = {val};")

    def emit_scalar_with_lane(self, ins, mn):
        segs = [x.strip() for x in ins.op_str.split(",")]
        dn = ins.reg_name(ins.operands[0].reg) or ""
        if dn[:1] not in "sd":
            raise NotImplementedError("scalar lane")
        fmem = "fs" if dn[0] == "s" else "fd"
        di = {"n": int(dn[1:]), "elem": dn[0]}
        a = self.fval(ins, ins.operands[1])
        bi = vec_info(segs[2])
        b = f"c->v[{bi['n']}].{fmem}[{bi['idx'] or 0}]" if bi else self.fval(ins, ins.operands[2])
        op = {"fadd": "+", "fsub": "-", "fmul": "*", "fdiv": "/", "fmla": "+", "fmls": "-"}[mn]
        if mn in ("fmla", "fmls"):
            self.w(f"c->v[{di['n']}].{fmem}[0] = c->v[{di['n']}].{fmem}[0] {op} ({a} * {b});")
        else:
            self.w(f"c->v[{di['n']}].{fmem}[0] = {a} {op} {b};")

    def emit_dup(self, ins):
        segs = [x.strip() for x in ins.op_str.split(",")]
        di = vec_info(segs[0])
        if di is None:
            raise NotImplementedError("dup")
        src = vec_info(segs[1])
        lanes = di["lanes"]
        el = di["elem"]
        imem = {"b": "b", "h": "h", "s": "s", "d": "d"}[el]
        cmap = {"b": "uint8_t", "h": "uint16_t", "s": "uint32_t", "d": "uint64_t"}
        if src and src["idx"] is not None:
            se = src["elem"]
            val = f"({cmap[el]})c->v[{src['n']}].{se}[{src['idx']}]"
        else:
            # scalar register source: its width follows the element size
            name = ins.reg_name(ins.operands[1].reg) or ""
            if name in ("wzr", "xzr"):
                val = "0"
            elif name.startswith("w"):
                val = f"(uint32_t)c->x[{int(name[1:])}]"
            elif name.startswith("x"):
                val = f"c->x[{int(name[1:])}]"
            else:
                raise NotImplementedError("dup scalar")
        self.w(f"for (c->nx_i = 0; c->nx_i < {lanes}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = {val};")

    def emit_struct_ldst(self, ins, mn):
        # The register list is brace-delimited and may itself contain commas
        # (ld4 {v0.s, v1.s, v2.s, v3.s}), so split after the closing brace.
        gm = re.match(r"^\{(.*?)\}\s*(?:\[(0x[0-9a-fA-F]+|\d+)\])?", ins.op_str)
        if gm:
            inner = gm.group(1)
            global_idx = int(gm.group(2), 0) if gm.group(2) else None
        else:
            inner = ins.op_str.split(",")[0].strip()
            global_idx = None
        regs = []
        for item in inner.split(","):
            m = re.match(r"^\s*v(\d+)\.(\d*)([bhsdq])(?:\[(0x[0-9a-fA-F]+|\d+)\])?\s*$", item)
            if not m:
                raise NotImplementedError(mn + " reg")
            idx = int(m.group(4), 0) if m.group(4) else global_idx
            # No explicit count means the 64-bit register form (v0.s = 2 lanes).
            regs.append((int(m.group(1)), int(m.group(2)) if m.group(2) else 0,
                         m.group(3), idx))
        if not regs:
            raise NotImplementedError(mn)
        mem = [o for o in ins.operands if o.type == ARM64_OP_MEM]
        if not mem:
            raise NotImplementedError(mn + " no mem")
        memop = mem[-1]
        addr = self.mem_addr(ins, memop)
        self.set_pc(ins.address)
        writeback = getattr(ins, "writeback", False)
        post = getattr(ins, "post_index", False)
        imm_after = 0
        if post:
            for o in ins.operands:
                if o.type == ARM64_OP_IMM:
                    imm_after = o.imm
                    break
            if not imm_after:
                # Some struct forms keep the post-index immediate only in the
                # disassembly text ("[x0], #8"), not in the operand list.
                pm = re.search(r"\]\s*,\s*#(0x[0-9a-fA-F]+|\d+)\s*$", ins.op_str)
                if pm:
                    imm_after = int(pm.group(1), 0)
        base_lv = None
        if writeback:
            bn = ins.reg_name(memop.mem.base) if memop.mem.base else None
            if bn == "sp":
                base_lv = "c->sp"
            elif bn in FUNC_REGS:
                base_lv = f"c->x[{FUNC_REGS[bn]}]"
            elif bn and bn[1:].isdigit():
                base_lv = f"c->x[{int(bn[1:])}]"
            self.w("{")
            self.indent += 1
            self.w(f"a = {addr};")
            addr = "a"
        el0 = regs[0][2]
        elem_bits = {"b": 8, "h": 16, "s": 32, "d": 64}.get(el0, 128)
        # An uncounted element list names the 64-bit register form.
        lanes = regs[0][1] or (1 if el0 == "q" else 64 // elem_bits)
        idx = regs[0][3]
        nregs = len(regs)
        store = mn.startswith("st")
        if idx is not None:
            for r, (rn, _lanes, el, ri) in enumerate(regs):
                use_idx = ri if ri is not None else 0
                bits = {"b": 8, "h": 16, "s": 32, "d": 64}.get(el, elem_bits)
                off = addr if r == 0 else f"({addr}) + {r * (bits // 8)}"
                if store:
                    self.w(f"nx_st{bits}(c, {off}, c->v[{rn}].{el}[{use_idx}]);")
                else:
                    self.w(f"c->v[{rn}].{el}[{use_idx}] = nx_ld{bits}(c, {off});")
        elif mn == "ld1r":
            for r, (rn, rlanes, el, _ri) in enumerate(regs):
                bits = {"b": 8, "h": 16, "s": 32, "d": 64}.get(el, elem_bits)
                ridx = rlanes or (1 if el == "q" else 64 // bits)
                off = addr if r == 0 else f"({addr}) + {r * (bits // 8)}"
                if bits == 128:
                    self.w(f"c->v[{rn}] = nx_ld128(c, {off});")
                    continue
                self.w(f"for (c->nx_i = 0; c->nx_i < {ridx}; c->nx_i++) c->v[{rn}].{el}[c->nx_i] = nx_ld{bits}(c, {off});")
        elif mn in ("ld1", "st1"):
            # A full 128-bit lane list moves the whole register; the 64-bit
            # form moves only the low half and must not clobber the rest.
            whole = lanes * elem_bits == 128
            total = lanes * (elem_bits // 8)
            for r, (rn, _rlanes, el, _ri) in enumerate(regs):
                off = addr if r == 0 else f"({addr}) + {r * total}"
                if whole:
                    if store:
                        self.w(f"nx_st128(c, {off}, c->v[{rn}]);")
                    else:
                        self.w(f"c->v[{rn}] = nx_ld128(c, {off});")
                else:
                    for i in range(lanes):
                        lane_off = off if i == 0 else f"({off}) + {i * (elem_bits // 8)}"
                        if store:
                            self.w(f"nx_st{elem_bits}(c, {lane_off}, c->v[{rn}].{el}[{i}]);")
                        else:
                            self.w(f"c->v[{rn}].{el}[{i}] = nx_ld{elem_bits}(c, {lane_off});")
        else:
            # ld2/ld3/ld4/st2/st3/st4: de-interleave/interleave `nregs` streams
            esz = elem_bits // 8
            stride = nregs
            for i in range(lanes):
                for r, (rn, _rlanes, el, _ri) in enumerate(regs):
                    off = (i * stride + r) * esz
                    a = f"({addr}) + {off}" if off else f"({addr})"
                    if store:
                        self.w(f"nx_st{elem_bits}(c, {a}, c->v[{rn}].{el}[{i}]);")
                    else:
                        self.w(f"c->v[{rn}].{el}[{i}] = nx_ld{elem_bits}(c, {a});")
        if writeback:
            if post:
                self.w(f"{base_lv} += {imm_after};")
            else:
                self.w(f"{base_lv} = a;")
            self.indent -= 1
            self.w("}")

    def emit_sysreg(self, ins, mn):
        s = ins.op_str
        self.set_pc(ins.address)
        if mn == "mrs":
            dst, sys = [x.strip() for x in s.split(",", 1)]
            if sys in ("tpidr_el0",):
                self.wr(ins, ins.operands[0], "c->tpidr_el0", 64)
            elif sys in ("tpidrro_el0",):
                self.wr(ins, ins.operands[0], "c->tpidrro_el0", 64)
            elif sys in ("cntvct_el0", "cntpct_el0"):
                self.wr(ins, ins.operands[0], "nx_read_counter()", 64)
            elif sys == "cntfrq_el0":
                self.wr(ins, ins.operands[0], "19200000ull", 64)
            elif sys == "ctr_el0":
                # Cortex-A57 cache type: DminLine=IminLine=4 (64 B lines).
                self.wr(ins, ins.operands[0], "0x8444C004ull", 64)
            elif sys == "fpcr":
                self.wr(ins, ins.operands[0], "c->fpcr", 64)
            elif sys == "fpsr":
                self.wr(ins, ins.operands[0], "(uint64_t)c->fpsr", 64)
            elif sys == "nzcv":
                self.wr(ins, ins.operands[0], "c->nzcv", 64)
            else:
                self.w(f'nx_unsupported(c, {ins.address:#x}ull, 0, "mrs {sys}");')
                self.w("return;")
        else:
            sys, src = [x.strip() for x in s.split(",", 1)]
            val = self.rv(ins, ins.operands[-1])
            if sys == "tpidr_el0":
                self.w(f"c->tpidr_el0 = {val};")
            elif sys == "tpidrro_el0":
                self.w(f"c->tpidrro_el0 = {val};")
            elif sys == "fpcr":
                self.w(f"c->fpcr = {val};")
            elif sys == "fpsr":
                self.w(f"c->fpsr = (uint32_t){val};")
            elif sys == "nzcv":
                self.w(f"c->nzcv = {val} & 0xF;")
            else:
                self.w(f'/* msr {sys} ignored */')

    def emit_simd_basic(self, ins, mn, ops):
        if mn == "mov" and is_v(ins, ops[0]):
            self.vwr(ins, ops[0], self.vrv(ins, ops[1]))
            return
        if mn == "movi":
            dst = ops[0]
            n = int(ins.reg_name(dst.reg)[1:])
            imm = ops[1].imm
            # Capstone expands the D mask, but H/S immediates still carry
            # their shift. MSL fills the vacated low bits with ones.
            info = vec_info(ins.op_str.split(",")[0])
            elem, lanes = (info["elem"], info["lanes"]) if info else ("d", 1)
            shift = ops[1].shift
            imm <<= shift.value
            if shift.type == ARM64_SFT_MSL:
                imm |= (1 << shift.value) - 1
            imm &= (1 << {"b": 8, "h": 16, "s": 32, "d": 64}[elem]) - 1
            self.w(f"c->v[{n}] = (V128){{0}};")
            if imm:
                self.w(f"for (int i = 0; i < {lanes}; ++i) c->v[{n}].{elem}[i] = {imm:#x}ull;")
            return
        if mn == "dup":
            self.emit_dup(ins)
            return
        if mn in ("ins", "umov", "smov"):
            segs = [x.strip() for x in ins.op_str.split(",")]
            emap = {"b": "b", "h": "h", "s": "s", "d": "d"}
            cmap = {"b": "uint8_t", "h": "uint16_t", "s": "uint32_t", "d": "uint64_t"}
            if mn == "ins":
                di = vec_info(segs[0])
                if di is None or di["idx"] is None:
                    raise NotImplementedError(mn)
                src = ins.operands[1]
                if is_vec(ins, src):
                    si = vec_info(segs[1])
                    if si is None or si["idx"] is None:
                        raise NotImplementedError(mn)
                    val = f"c->v[{si['n']}].{emap[di['elem']]}[{si['idx']}]"
                else:
                    val = f"({cmap[di['elem']]}){self.rv(ins, src)}"
                self.w(f"c->v[{di['n']}].{emap[di['elem']]}[{di['idx']}] = {val};")
                return
            si = vec_info(segs[1]) if len(segs) > 1 else None
            if si is None or si["idx"] is None:
                raise NotImplementedError(mn)
            lane = f"c->v[{si['n']}].{emap[si['elem']]}[{si['idx']}]"
            bits = self.bits_of(ins, ops[0])
            if mn == "umov":
                self.wr(ins, ops[0], lane, bits)
            else:
                stype = {"b": "int8_t", "h": "int16_t", "s": "int32_t", "d": "int64_t"}[si["elem"]]
                self.wr(ins, ops[0], f"(uint{bits}_t)({stype}){lane}", bits)
            return
        raise NotImplementedError(mn)

    # ---------- functions ----------
    def emit_function(self, func: Function, extra_starts=()):
        self.fn_start, self.fn_end = func.start, func.end
        if not func.insns:
            self.w(f"void fn_{self.module}_{func.start:x}(Ctx *c) {{")
            self.w(f'  nx_unsupported(c, {self.base + func.start:#x}ull, 0, "oversized function");')
            self.w("}")
            self.w("")
            return
        self.insn_addrs = {i.address for i in func.insns}
        self.all_labels = any(i.mnemonic == "br" for i in func.insns)
        self.block_starts = {func.start}
        for k, ins in enumerate(func.insns):
            mn = ins.mnemonic
            if mn in ("b", "br", "ret", "udf") or mn.startswith("b.") or mn in ("cbz", "cbnz", "tbz", "tbnz"):
                if k + 1 < len(func.insns):
                    self.block_starts.add(func.insns[k + 1].address)
            if mn in ("b", "bl") or mn.startswith("b.") or mn in ("cbz", "cbnz", "tbz", "tbnz"):
                t = self.branch_target(ins)
                if t is not None and func.start <= t < func.end:
                    self.block_starts.add(t)
        for t in extra_starts:
            if func.start <= t < func.end and t in self.insn_addrs:
                self.block_starts.add(t)
        self.terminated = False
        self.cur_pc = -1
        self.w(f"void fn_{self.module}_{func.start:x}(Ctx *c) {{")
        self.indent = 1
        self.w("uint64_t a;")
        targets = set()
        for ins in func.insns:
            if ins.mnemonic in ("b", "bl") or ins.mnemonic.startswith("b.") or ins.mnemonic in ("cbz", "cbnz", "tbz", "tbnz"):
                t = self.branch_target(ins)
                if t is not None and func.start <= t < func.end and t in self.insn_addrs:
                    targets.add(t)
        for ins in func.insns:
            if ins.address in self.block_starts:
                self.w(f"L_{ins.address:x}:;")
            self.emit_probes(ins.address)
            self.emit_insn(ins)
        if not self.terminated and func.end < self.text_end:
            self.set_pc(func.end)
            self.w(f"c->nx_next = {self.base + func.end:#x}ull; __attribute__((musttail)) return nx_dispatch(c);")
        self.w("}")
        self.w("")


def _emit_range(em: Emitter, st: int, end: int, funcs: list[int]) -> None:
    # A huge eh_frame range is usually data or a mis-bounded FDE, but BotW has
    # one genuine ~600 KiB function (module main 0xfb62f0..0x104bd00: 153k
    # instructions, one ret, thousands of calls). The block chunker below keeps
    # C/wasm function sizes legal for such ranges, so only stub absurdly large
    # spans, which are far more likely to be data.
    if end - st > 0x400000:  # >4 MiB: almost certainly data, not code
        em.emit_function(Function(st, end, []))
        funcs.append(st)
        return
    insns = [x for x in em.md.disasm(em.image[st:end], st)]
    if not insns:
        return
    import bisect as _bisect
    jt: list[int] = []
    if em.jump_targets:
        i = _bisect.bisect_left(em.jump_targets, st)
        while i < len(em.jump_targets) and em.jump_targets[i] < end:
            jt.append(em.jump_targets[i])
            i += 1
    if len(insns) <= 512:
        em.emit_function(Function(st, end, insns), jt)
        funcs.append(st)
        return
    # Large function: emit one C function per basic block, so wasm locals stay
    # small. A range with few branches (jump tables, long straight-line code)
    # would otherwise become one giant C function that exceeds the wasm engine's
    # 50k-local limit at -O0, so chunk it every CHUNK instructions too.
    CHUNK = 192
    starts = {st}
    for ins in insns:
        mn = ins.mnemonic
        if mn in ("b", "br", "ret", "udf") or mn.startswith("b.") or mn in ("cbz", "cbnz", "tbz", "tbnz"):
            if ins.address + 4 < end:
                starts.add(ins.address + 4)
            t = em.branch_target(ins)
            if t is not None and st <= t < end:
                starts.add(t)
    for t in jt:
        if st <= t < end and t % 4 == 0:
            starts.add(t)
    for k in range(CHUNK, len(insns), CHUNK):
        starts.add(insns[k].address)
    blocks = sorted(x for x in starts if st <= x < end and x % 4 == 0)
    idx = 0
    n = len(insns)
    for k, a in enumerate(blocks):
        b = blocks[k + 1] if k + 1 < len(blocks) else end
        while idx < n and insns[idx].address < a:
            idx += 1
        j = idx
        while j < n and insns[j].address < b:
            j += 1
        seg = insns[idx:j]
        if seg:
            em.emit_function(Function(a, b, seg))
            funcs.append(a)


def lift_module(module: str, base: int, image: bytes, starts: list[int], text_end: int,
                limit: int | None = None, only: int | None = None,
                start_index: int = 0, max_primary: int | None = None,
                jump_targets: list[int] | None = None,
                probes: dict[int, list[dict]] | None = None) -> tuple[str, list[int], int]:
    em = Emitter(module, base, image, set(starts), text_end, jump_targets, probes)
    funcs: list[int] = []
    i = start_index
    done = 0
    while i < len(starts):
        st = starts[i]
        if only is not None and st != only:
            i += 1
            continue
        end = starts[i + 1] if i + 1 < len(starts) else text_end
        _emit_range(em, st, end, funcs)
        i += 1
        done += 1
        if only is not None:
            break
        if limit is not None and done >= limit:
            break
        if max_primary is not None and done >= max_primary:
            break
    body = "\n".join(em.out)
    return body, funcs, i


def lift_extras(module: str, base: int, image: bytes, starts: list[int], text_end: int,
                extras: list[int], jump_targets: list[int] | None = None,
                probes: dict[int, list[dict]] | None = None) -> tuple[str, list[int]]:
    """Lift function-pointer targets that lie inside an eh_frame function as
    separate entry copies, leaving the primary function's boundaries intact.

    Ranges are cut at the next primary start *and* at the next extra target, so
    no address is emitted (and defined) twice.
    """
    import bisect
    em = Emitter(module + "x", base, image, set(starts) | set(extras), text_end, jump_targets,
                 probes)
    funcs: list[int] = []
    ex = sorted(set(extras))
    primary = sorted(starts)
    for k, t in enumerate(ex):
        i = bisect.bisect_right(primary, t) - 1
        if i < 0:
            continue
        end = primary[i + 1] if i + 1 < len(primary) else text_end
        if k + 1 < len(ex) and ex[k + 1] < end:
            end = ex[k + 1]
        if end <= t:
            continue
        _emit_range(em, t, end, funcs)
    return "\n".join(em.out), funcs
