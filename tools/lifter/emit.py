"""AArch64 -> C emitter (initial subset).

The emitted C operates on ``Ctx`` and calls helpers from runtime/include.
Control flow inside a function uses goto labels; calls and indirect branches go
through the generated guest-PC dispatch table.
"""
from __future__ import annotations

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
    name = ins.reg_name(op.reg) or ""
    return name[:1] in ("v", "q", "d", "s", "h", "b") and name[1:].isdigit()


@dataclass
class Function:
    start: int
    end: int
    insns: list = field(default_factory=list)


class Emitter:
    def __init__(self, module: str, base: int, image: bytes, starts: set[int], text_end: int):
        self.module = module
        self.base = base
        self.image = image
        self.starts = starts
        self.text_end = text_end
        self.md = Cs(CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN)
        self.md.detail = True
        self.md.skipdata = True
        self.out: list[str] = []
        self.indent = 1
        self.cur_pc = -1
        self.labels: set[int] = set()
        self.fn_start = 0
        self.fn_end = 0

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

    def vindex(self, ins, op) -> int | None:
        vi = getattr(op, "vector_index", -1)
        return None if vi is None or vi < 0 else vi

    def wr(self, ins, op, expr: str, bits: int):
        name = ins.reg_name(op.reg) or ""
        if name == "sp":
            self.w(f"c->sp = ({expr});")
        elif name.startswith("w"):
            self.w(f"c->x[{int(name[1:])}] = (uint32_t)({expr});")
        elif name.startswith("x") or name in FUNC_REGS:
            n = FUNC_REGS.get(name, int(name[1:]) if name[1:].isdigit() else None)
            self.w(f"c->x[{n}] = ({expr});")
        elif name.startswith("q") or name.startswith("d") or name.startswith("s"):
            raise NotImplementedError("vector destination via wr")
        elif name in ("xzr", "wzr"):
            pass
        else:
            raise NotImplementedError(f"dest register {name}")

    def vwr(self, ins, op, expr: str):
        name = ins.reg_name(op.reg) or ""
        self.w(f"c->v[{int(name[1:])}] = ({expr});")

    def bits_of(self, ins, op) -> int:
        return 32 if is_w(ins, op) else 64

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
        for op in ins.operands:
            if op.type == ARM64_OP_IMM:
                return op.imm
        return None

    def inside(self, target: int) -> bool:
        return self.fn_start <= target < self.fn_end

    def emit_branch(self, ins, target: int, conditional: str | None = None):
        if self.inside(target):
            cond = f"if ({conditional}) " if conditional else ""
            self.w(f"{cond}goto L_{target:x};")
        else:
            self.set_pc(ins.address)
            if conditional:
                self.w(f"if ({conditional}) {{ nx_dispatch(c, {self.base + target:#x}ull); return; }}")
            else:
                self.w(f"nx_dispatch(c, {self.base + target:#x}ull); return;")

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
            nm = ins.reg_name(op.mem.index)
            idx = f"c->x[{int(nm[1:])}]" if nm and nm[0] == "x" else f"((uint32_t)c->x[{int(nm[1:])}])"
            sh = getattr(op, "shift", None)
            sv = getattr(sh, "value", 0) if sh else 0
            if sv:
                idx = f"nx_lsl({idx}, {sv}, 64)"
            expr = f"({expr} + {idx})"
        return expr

    def emit_ld_st(self, ins, mn: str, ops):
        dst = ops[0]
        mem = ops[1] if len(ops) > 1 else None
        if mem is None:
            raise NotImplementedError(mn)

        # Literal loads: ldr xN, #imm (the second operand is an absolute offset).
        if mem.type != ARM64_OP_MEM:
            if mem.type == ARM64_OP_IMM:
                self.set_pc(ins.address)
                addr = f"{self.base + mem.imm:#x}ull"
                if is_v(ins, dst):
                    n = int(ins.reg_name(dst.reg)[1:])
                    self.w(f"c->v[{n}] = nx_ld128(c, {addr});")
                elif mn == "ldrsw":
                    self.wr(ins, dst, f"(uint64_t)(int64_t)(int32_t)nx_ld32(c, {addr})", 64)
                elif is_w(ins, dst):
                    self.wr(ins, dst, f"nx_ld32(c, {addr})", 32)
                else:
                    self.wr(ins, dst, f"nx_ld64(c, {addr})", 64)
                return
            raise NotImplementedError("load without memory operand")

        writeback = getattr(ins, "writeback", False)
        post = getattr(ins, "post_index", False)
        imm_after = 0
        if post:
            for o in ops[2:]:
                if o.type == ARM64_OP_IMM:
                    imm_after = o.imm
                    break

        self.set_pc(ins.address)
        self.w("{")
        self.indent += 1
        base_reg = mem.mem.base
        base_name = ins.reg_name(base_reg) if base_reg else None
        base_lv = "c->sp" if base_name == "sp" else (
            f"c->x[{FUNC_REGS[base_name]}]" if base_name in FUNC_REGS else
            f"c->x[{int(base_name[1:])}]" if base_name and base_name[1:].isdigit() else "0")
        addr_expr = self.mem_addr(ins, mem)
        if writeback:
            self.w(f"uint64_t a = {addr_expr};")
            addr_expr = "a"

        if mn in ("ldp", "ldnp"):
            d1, d2, m = ops[0], ops[1], ops[2]
            for i, d in enumerate((d1, d2)):
                self.emit_one_load(ins, d, f"({addr_expr} + {i * 8})", "ldr")
        elif mn in ("stp", "stnp"):
            s1, s2, m = ops[0], ops[1], ops[2]
            for i, s in enumerate((s1, s2)):
                self.emit_one_store(ins, s, f"({addr_expr} + {i * 8})", "str")
        elif mn in ("ldr", "ldur", "ldrb", "ldrh", "ldrsb", "ldrsh", "ldrsw"):
            self.emit_one_load(ins, dst, addr_expr, mn)
        elif mn in ("str", "stur", "strb", "strh"):
            self.emit_one_store(ins, dst, addr_expr, mn)
        else:
            raise NotImplementedError(mn)

        if writeback:
            if post:
                self.w(f"{base_lv} += {imm_after};")
            else:
                self.w(f"{base_lv} = a;")
        self.indent -= 1
        self.w("}")

    def emit_one_load(self, ins, dst, addr, mn):
        name = ins.reg_name(dst.reg) or ""
        if name.startswith("q"):
            self.w(f"c->v[{int(name[1:])}] = nx_ld128(c, {addr});")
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
        elif mn == "strb":
            self.w(f"nx_st8(c, {addr}, (uint8_t){self.rv(ins, src)});")
        elif mn == "strh":
            self.w(f"nx_st16(c, {addr}, (uint16_t){self.rv(ins, src)});")
        elif is_w(ins, src):
            self.w(f"nx_st32(c, {addr}, (uint32_t){self.rv(ins, src)});")
        else:
            self.w(f"nx_st64(c, {addr}, {self.rv(ins, src)});")

    # ---------- instructions ----------
    def emit_insn(self, ins):
        mn = ins.mnemonic
        ops = ins.operands
        try:
            self._emit(ins, mn, ops)
        except NotImplementedError as e:
            self.w(f'nx_unsupported(c, {ins.address:#x}ull, {ins.bytes[0] | (ins.bytes[1] << 8) | (ins.bytes[2] << 16) | (ins.bytes[3] << 24):#010x}ull, "{mn}");')
            self.w("return;")

    def _emit(self, ins, mn, ops):
        if mn in ("nop", "hint", "prfm", "prfum", "isb", "yield", "sev", "sevl", "wfe", "wfi"):
            return
        if mn in ("dmb", "dsb"):
            self.w("__atomic_thread_fence(__ATOMIC_SEQ_CST);")
            return

        if mn == "mov":
            dst, src = ops[0], ops[1]
            if is_v(ins, dst):
                self.vwr(ins, dst, self.vrv(ins, src))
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
            bv = self.shifted(ins, b, bits) if b.type == ARM64_OP_REG else self.rv(ins, b)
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

        if mn in ("and", "ands", "orr", "eor", "bic", "bics", "tst", "mvn"):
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

        if mn in ("sxtb", "sxth", "sxtw", "uxtb", "uxth", "uxtw"):
            dst, src = ops[0], ops[1]
            bits = self.bits_of(ins, dst)
            n = {"sxtb": 8, "sxth": 16, "sxtw": 32, "uxtb": 8, "uxth": 16, "uxtw": 32}[mn]
            fn = "nx_sext" if mn.startswith("s") else "nx_zext"
            self.wr(ins, dst, f"{fn}({self.rv(ins, src)}, {n})", bits)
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
            self.w(f"c->x[30] = {self.base + ins.address + 4:#x}ull;")
            self.w(f"nx_dispatch(c, {self.base + ops[0].imm:#x}ull);")
            return

        if mn == "blr":
            self.set_pc(ins.address)
            self.w(f"c->x[30] = {self.base + ins.address + 4:#x}ull;")
            self.w(f"nx_dispatch(c, {self.rv(ins, ops[0])});")
            return

        if mn == "br":
            self.set_pc(ins.address)
            self.w(f"nx_dispatch(c, {self.rv(ins, ops[0])});")
            self.w("return;")
            return

        if mn == "ret":
            self.w("return;")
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
            a = self.rv(ins, ops[0])
            b = self.rv(ins, ops[1]) if len(ops) > 1 else "0.0"
            self.w(f"nx_fcmp(c, (double){a}, (double){b});")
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
            if sys == "tpidr_el0":
                self.w(f"c->tpidr_el0 = {self.rv(ins, ins.operands[0])};")
            elif sys == "tpidrro_el0":
                self.w(f"c->tpidrro_el0 = {self.rv(ins, ins.operands[0])};")
            elif sys == "fpcr":
                self.w(f"c->fpcr = {self.rv(ins, ins.operands[0])};")
            elif sys == "fpsr":
                self.w(f"c->fpsr = (uint32_t){self.rv(ins, ins.operands[0])};")
            elif sys == "nzcv":
                self.w(f"c->nzcv = {self.rv(ins, ins.operands[0])} & 0xF;")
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
                self.w(f"for (int i = 0; i < 16; i++) c->v[{n}].b[i] = {imm & 0xFF:#x};")
            return
        if mn == "dup":
            dst, src = ops[0], ops[1]
            dn = int(ins.reg_name(dst.reg)[1:])
            sn = ins.reg_name(src.reg) or ""
            if sn[0] in "xw":
                v = self.rv(ins, src)
                self.w(f"for (int i = 0; i < 4; i++) c->v[{dn}].s[i] = (uint32_t){v};")
            else:
                self.vwr(ins, dst, self.vrv(ins, src))
            return
        if mn in ("ins", "umov", "smov"):
            # Keep a conservative subset; unsupported otherwise.
            raise NotImplementedError(mn)
        raise NotImplementedError(mn)

    # ---------- functions ----------
    def emit_function(self, func: Function):
        self.fn_start, self.fn_end = func.start, func.end
        self.cur_pc = -1
        self.w(f"void fn_{self.module}_{func.start:x}(Ctx *c) {{")
        self.indent = 1
        targets = set()
        for ins in func.insns:
            if ins.mnemonic in ("b", "bl") or ins.mnemonic.startswith("b.") or ins.mnemonic in ("cbz", "cbnz", "tbz", "tbnz"):
                t = self.branch_target(ins)
                if t is not None and func.start <= t < func.end:
                    targets.add(t)
        for ins in func.insns:
            if ins.address in targets:
                self.w(f"L_{ins.address:x}:;")
            self.emit_insn(ins)
        self.w("}")
        self.w("")


def lift_module(module: str, base: int, image: bytes, starts: list[int], text_end: int,
                limit: int | None = None, only: int | None = None) -> tuple[str, list[int]]:
    em = Emitter(module, base, image, set(starts), text_end)
    funcs: list[int] = []
    for i, st in enumerate(starts):
        if only is not None and st != only:
            continue
        end = starts[i + 1] if i + 1 < len(starts) else text_end
        insns = [x for x in em.md.disasm(image[st:end], st)]
        if not insns:
            continue
        if sum(x.size for x in insns) == 0:
            continue
        em.emit_function(Function(st, end, insns))
        funcs.append(st)
        if limit is not None and len(funcs) >= limit:
            break
    body = "\n".join(em.out)
    return body, funcs
