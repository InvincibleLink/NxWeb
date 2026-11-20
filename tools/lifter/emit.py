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
    ARM64_SFT_LSL, ARM64_SFT_LSR, ARM64_SFT_ASR, ARM64_SFT_ROR,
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


_VEC = re.compile(r"v(\d+)\.(\d+)?([bhsdq])(?:\[(\d+)\])?")


def vec_info(text: str):
    m = _VEC.search(text)
    if not m:
        return None
    return {
        "n": int(m.group(1)),
        "lanes": int(m.group(2)) if m.group(2) else 1,
        "elem": m.group(3),
        "idx": int(m.group(4)) if m.group(4) else None,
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
                 jump_targets: list[int] | None = None):
        self.module = module
        self.base = base
        self.image = image
        self.starts = starts
        self.text_end = text_end
        self.jump_targets = list(jump_targets) if jump_targets else []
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
            self.w(f"c->v[{int(name[1:])}].fs[0] = nx_ld32(c, {addr});")
        elif name[:1] == "d" and name[1:].isdigit():
            self.w(f"c->v[{int(name[1:])}].fd[0] = nx_ld64(c, {addr});")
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
        if mn in ("nop", "hint", "prfm", "prfum", "isb", "yield", "sev", "sevl", "wfe", "wfi", "clrex"):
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
            if mn in ("add", "sub", "mul") and not fmem:
                a = vec_info(segs[1]); b = vec_info(segs[2])
                b_expr = f"c->v[{b['n']}].{imem}[{b['idx']}]" if b["idx"] is not None else f"c->v[{b['n']}].{imem}[c->nx_i]"
                op = {"add": "+", "sub": "-", "mul": "*"}[mn]
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = ({ctype})(c->v[{a['n']}].{imem}[c->nx_i] {op} {b_expr});")
                return
            if mn in ("and", "orr", "eor", "bic"):
                a = vec_info(segs[1]); b = vec_info(segs[2])
                op = {"and": "&", "orr": "|", "eor": "^", "bic": "&~"}[mn]
                self.w(f"for (c->nx_i = 0; c->nx_i < 16; c->nx_i++) c->v[{di['n']}].b[c->nx_i] = c->v[{a['n']}].b[c->nx_i] {op} c->v[{b['n']}].b[c->nx_i];")
                return
            if mn == "ext":
                a = vec_info(segs[1]); b = vec_info(segs[2]); imm = ops[3].imm
                self.w(f"{{ /*c->nx_t*/ for (c->nx_i = 0; c->nx_i < 16; c->nx_i++) {{ c->nx_k = c->nx_i + {imm}; c->nx_t.b[c->nx_i] = (c->nx_k < 16) ? c->v[{a['n']}].b[c->nx_k] : c->v[{b['n']}].b[c->nx_k - 16]; }} c->v[{di['n']}] = c->nx_t; }}")
                return
            if mn in ("zip1", "zip2", "uzp1", "uzp2", "trn1", "trn2"):
                a = vec_info(segs[1]); b = vec_info(segs[2])
                half = n // 2
                self.w("{")
                self.indent += 1
                for i in range(n):
                    if mn.startswith("zip"):
                        src = a if (i % 2 == (0 if mn == "zip1" else 1)) else b
                        j = (i // 2) + (half if mn == "zip2" else 0)
                        self.w(f"c->v[{di['n']}].{imem}[{i}] = c->v[{src['n']}].{imem}[{j}];")
                    elif mn.startswith("uzp"):
                        src = a if i < half else b
                        j = (i % half) * 2 + (0 if mn == "uzp1" else 1)
                        self.w(f"c->v[{di['n']}].{imem}[{i}] = c->v[{src['n']}].{imem}[{j}];")
                    else:  # trn
                        src = a if i % 2 == 0 else b
                        j = (i // 2) * 2 + (0 if mn == "trn1" else 1)
                        self.w(f"c->v[{di['n']}].{imem}[{i}] = c->v[{src['n']}].{imem}[{j}];")
                self.indent -= 1
                self.w("}")
                return
            if mn == "rev64":
                a = vec_info(segs[1])
                self.w("{")
                self.indent += 1
                for g in range(16 // 8):
                    for j in range(8):
                        self.w(f"c->v[{di['n']}].b[{g*8+j}] = c->v[{a['n']}].b[{g*8+7-j}];")
                self.indent -= 1
                self.w("}")
                return
            if mn == "faddp" and fmem:
                a = vec_info(segs[1]); b = vec_info(segs[2])
                if el == "s":
                    self.w(f"{{ /*c->nx_t*/ for (c->nx_i = 0; c->nx_i < {n//2}; c->nx_i++) c->nx_t.fs[c->nx_i] = c->v[{a['n']}].fs[2*c->nx_i] + c->v[{a['n']}].fs[2*c->nx_i+1]; for (c->nx_i = 0; c->nx_i < {n//2}; c->nx_i++) c->nx_t.fs[{n//2}+c->nx_i] = c->v[{b['n']}].fs[2*c->nx_i] + c->v[{b['n']}].fs[2*c->nx_i+1]; c->v[{di['n']}] = c->nx_t; }}")
                else:
                    self.w(f"{{ /*c->nx_t*/ for (c->nx_i = 0; c->nx_i < {n//2}; c->nx_i++) c->nx_t.fd[c->nx_i] = c->v[{a['n']}].fd[2*c->nx_i] + c->v[{a['n']}].fd[2*c->nx_i+1]; for (c->nx_i = 0; c->nx_i < {n//2}; c->nx_i++) c->nx_t.fd[{n//2}+c->nx_i] = c->v[{b['n']}].fd[2*c->nx_i] + c->v[{b['n']}].fd[2*c->nx_i+1]; c->v[{di['n']}] = c->nx_t; }}")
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
                a = vec_info(segs[1].replace("{", "").replace("}", "")); b = vec_info(segs[2])
                self.w(f"for (c->nx_i = 0; c->nx_i < {n}; c->nx_i++) {{ c->nx_k = c->v[{b['n']}].b[c->nx_i]; c->v[{di['n']}].b[c->nx_i] = (c->nx_k < 16) ? c->v[{a['n']}].b[c->nx_k] : 0; }}")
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
            if mn in ("xtn", "xtn2", "sxtl", "uxtl", "sshll", "ushll"):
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
                # widening: dst lanes are half the source lanes, source element is half dst width
                shift = ins.operands[2].imm if len(ins.operands) > 2 and ins.operands[2].type == ARM64_OP_IMM else 0
                dstbits = srcbits * 2
                signed = mn.startswith(("sxtl", "sshll"))
                self.w(f"for (c->nx_i = 0; c->nx_i < {n//2}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = ({'int%d_t' % dstbits if signed else 'uint%d_t' % dstbits})(c->v[{a['n']}].{aim}[c->nx_i] << {shift});")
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

        if mn in ("and", "ands", "orr", "orn", "eor", "bic", "bics", "tst", "mvn"):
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
            mask = ((1 << width) - 1) << lsb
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

        if mn in ("mul", "madd", "msub"):
            if mn == "mul":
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
            dst, a = ops[0], ops[1]
            bits = self.bits_of(ins, dst)
            self.wr(ins, dst, f"nx_sub{bits}(c, 0, {self.rv(ins, a)}, {1 if mn == 'negs' else 0})", bits)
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
            dn = ins.reg_name(dst.reg)
            bits = self.bits_of(ins, src)
            ty = ("int%d_t" if mn == "scvtf" else "uint%d_t") % bits
            self.w(f"c->v[{int(dn[1:])}].{'fs' if dn[0]=='s' else 'fd'}[0] = ({'float' if dn[0]=='s' else 'double'})(({ty}){self.rv(ins, src)});")
            return

        if mn.startswith("fcvtzs") or mn.startswith("fcvtzu"):
            dst, src = ops[0], ops[1]
            bits = self.bits_of(ins, dst)
            ty = "int%d_t" % bits if mn.startswith("fcvtzs") else "uint%d_t" % bits
            self.wr(ins, dst, f"({ty})__builtin_trunc({self.rv(ins, src)})", bits)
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
            imem = {"b": "b", "h": "h", "s": "s", "d": "d"}[el]
            if si["idx"] is not None:
                self.w(f"for (c->nx_i = 0; c->nx_i < {di['lanes']}; c->nx_i++) c->v[{di['n']}].{imem}[c->nx_i] = c->v[{si['n']}].{imem}[{si['idx']}];")
            else:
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
        if src and src["idx"] is not None:
            val = f"c->v[{src['n']}].{imem}[{src['idx']}]"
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
        m = re.search(r"\{v(\d+)\.(\d*)([bhsdq])\}(?:\[(\d+)\])?", ins.op_str)
        if not m:
            raise NotImplementedError(mn)
        n, lanes, el, idx = int(m.group(1)), m.group(2), m.group(3), m.group(4)
        mem = [o for o in ins.operands if o.type == ARM64_OP_MEM]
        if not mem:
            raise NotImplementedError(mn + " no mem")
        addr = self.mem_addr(ins, mem[-1])
        self.set_pc(ins.address)
        if el == "q":
            if mn == "st1":
                self.w(f"nx_st128(c, {addr}, c->v[{n}]);")
            else:
                self.w(f"c->v[{n}] = nx_ld128(c, {addr});")
            return
        bits = {"b": 8, "h": 16, "s": 32, "d": 64}[el]
        ctype = {8: "uint8_t", 16: "uint16_t", 32: "uint32_t", 64: "uint64_t"}[bits]
        if idx is not None:
            li = int(idx)
            if mn == "st1":
                self.w(f"nx_st{bits}(c, {addr}, c->v[{n}].{el}[{li}]);")
            elif mn == "ld1r":
                self.w(f"for (c->nx_i = 0; c->nx_i < {lanes or 1}; c->nx_i++) c->v[{n}].{el}[c->nx_i] = nx_ld{bits}(c, {addr});")
            else:
                self.w(f"c->v[{n}].{el}[{li}] = nx_ld{bits}(c, {addr});")
        else:
            if mn == "st1":
                self.w(f"nx_st128(c, {addr}, c->v[{n}]);")
            else:
                self.w(f"c->v[{n}] = nx_ld128(c, {addr});")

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
            # Common: all zero (2d/16b). Otherwise broadcast the low byte.
            self.w(f"c->v[{n}] = (V128){{0}};")
            if imm:
                self.w(f"for (c->nx_i = 0; c->nx_i < 16; c->nx_i++) c->v[{n}].b[c->nx_i] = {imm & 0xFF:#x};")
            return
        if mn == "dup":
            self.emit_dup(ins)
            return
        if mn in ("ins", "umov", "smov"):
            # Keep a conservative subset; unsupported otherwise.
            raise NotImplementedError(mn)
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
            self.emit_insn(ins)
        if not self.terminated and func.end < self.text_end:
            self.set_pc(func.end)
            self.w(f"c->nx_next = {self.base + func.end:#x}ull; __attribute__((musttail)) return nx_dispatch(c);")
        self.w("}")
        self.w("")


def _emit_range(em: Emitter, st: int, end: int, funcs: list[int]) -> None:
    if end - st > 0x40000:  # >256 KiB: data / mis-bounded eh_frame range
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
                jump_targets: list[int] | None = None) -> tuple[str, list[int], int]:
    em = Emitter(module, base, image, set(starts), text_end, jump_targets)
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
                extras: list[int], jump_targets: list[int] | None = None) -> tuple[str, list[int]]:
    """Lift function-pointer targets that lie inside an eh_frame function as
    separate entry copies, leaving the primary function's boundaries intact.

    Ranges are cut at the next primary start *and* at the next extra target, so
    no address is emitted (and defined) twice.
    """
    import bisect
    em = Emitter(module + "x", base, image, set(starts) | set(extras), text_end, jump_targets)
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
