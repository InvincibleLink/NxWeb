#!/usr/bin/env python3
"""Rewrite Ryujinx SPIR-V into the subset naga/WebGPU can read.

Reality of the input: Ryujinx's OpenGL-style output binds each texture as a
*combined* sampled image (OpTypeSampledImage variable, loaded and passed
straight to OpImageSample*), while naga's IR (and WGSL) requires separate
image and sampler bindings combined by OpSampledImage. It also emits
gl_PerVertex/gl_PointSize, which WGSL has no equivalent for, and
OpImageQueryLod, which naga does not implement.

passes:
  combined   split each combined image variable into image + sampler variables;
             the sampler gets a fresh binding in the same descriptor set,
             recorded in the report so the runtime can bind it
  pointsize  drop the gl_PointSize struct member write (BOTW draws triangles)
             and turn a read-back into 1.0; the unused member is then culled
             by naga
  pointcoord reads of gl_PointCoord become vec2(0,0) (undefined for triangles)
  lod        OpImageQueryLod becomes vec2(0,0), i.e. base level
"""
import struct

MAGIC = 0x07230203
OP_NAME = 5
OP_LINE = 8
OP_EXT_INST = 12
OP_ENTRY_POINT = 15
OP_TYPE_FLOAT = 22
OP_TYPE_INT = 21
OP_TYPE_VECTOR = 23
OP_TYPE_IMAGE = 25
OP_TYPE_SAMPLER = 26
OP_TYPE_SAMPLED_IMAGE = 27
OP_TYPE_POINTER = 32
OP_CONSTANT = 43
OP_CONSTANT_COMPOSITE = 44
OP_FUNCTION = 54
OP_VARIABLE = 59
OP_LOAD = 61
OP_STORE = 62
OP_ACCESS_CHAIN = 65
OP_IN_BOUNDS_ACCESS_CHAIN = 66
OP_DECORATE = 71
OP_MEMBER_DECORATE = 72
OP_VECTOR_SHUFFLE = 79
OP_COMPOSITE_EXTRACT = 81
OP_COMPOSITE_INSERT = 82
OP_SAMPLED_IMAGE = 86
OP_IMAGE_QUERY_LOD = 105
OP_IS_NAN = 156
OP_FUNORD_NOT_EQUAL = 183
OP_LOOP_MERGE = 246
OP_SELECTION_MERGE = 247
OP_SWITCH = 251
DEC_BUILTIN = 11
DEC_DESCRIPTOR_SET = 34
DEC_BINDING = 33
BUILTIN_POINT_SIZE = 1
BUILTIN_POINT_COORD = 16
BUILTIN_BASE_INSTANCE = 4425
SC_UNIFORM_CONSTANT = 0
TYPE_OPS = range(19, 40)


class Instr:
    __slots__ = ('op', 'args')

    def __init__(self, op, args):
        self.op, self.args = op, list(args)

    def words(self):
        return [(len(self.args) + 1) << 16 | self.op, *self.args]

    def __repr__(self):
        return f'({self.op}, {self.args})'


def decode(data):
    w = list(struct.unpack('<%dI' % (len(data) // 4), data))
    if not w or w[0] != MAGIC:
        raise ValueError('not SPIR-V')
    ins, i = [], 5
    while i < len(w):
        wc, op = w[i] >> 16, w[i] & 0xFFFF
        if wc == 0:
            break
        ins.append(Instr(op, w[i + 1:i + wc]))
        i += wc
    return w[:5], ins


def encode(header, ins):
    words = list(header)
    for x in ins:
        words += x.words()
    return struct.pack('<%dI' % len(words), *words)


def interface_start(ep_args):
    """Index of the first interface id in OpEntryPoint (after the name string)."""
    j = 2
    while j < len(ep_args) and not any((ep_args[j] >> (8 * k)) & 0xFF == 0 for k in range(4)):
        j += 1
    return j + 1


class Transformer:
    def __init__(self, header, ins):
        self.header = list(header)
        self.bound = header[3]
        self.ins = ins
        self.combined = {}
        self.decor_before = []
        self.sampler_pending = {}
        self.report = dict(combined=0, loads=0, point_size=0, point_coord=0,
                           base_instance=0, image_format=0, lod=0, isnan=0,
                           float_const=0, added_bindings={})

    def new_id(self):
        self.bound += 1
        return self.bound - 1

    # ---- discovery helpers -------------------------------------------------
    def scan(self):
        self.types, self.vars, self.consts = {}, {}, {}
        self.var_instr = {}
        self.set_of, self.binding_of = {}, {}
        self.member_builtin, self.builtin_of = {}, {}
        first_fn = next((k for k, x in enumerate(self.ins) if x.op == OP_FUNCTION), len(self.ins))
        for k, x in enumerate(self.ins):
            a = x.args
            if x.op == OP_TYPE_IMAGE:
                self.types[a[0]] = ('image', a[1:])
            elif x.op == OP_TYPE_SAMPLED_IMAGE:
                self.types[a[0]] = ('sampled', a[1:])
            elif x.op == OP_TYPE_SAMPLER:
                self.types[a[0]] = ('sampler', [])
            elif x.op == OP_TYPE_POINTER:
                self.types[a[0]] = ('ptr', a[1:])
            elif x.op == OP_TYPE_FLOAT:
                self.types[a[0]] = ('float', a[1:])
            elif x.op == OP_TYPE_INT:
                self.types[a[0]] = ('int', a[1:])
            elif x.op == OP_TYPE_VECTOR:
                self.types[a[0]] = ('vector', a[1:])
            elif x.op == OP_CONSTANT:
                self.consts[a[1]] = a[2]
            elif x.op == OP_VARIABLE and k < first_fn:
                self.vars[a[1]] = (a[0], a[2])
                self.var_instr[a[1]] = x
            elif x.op == OP_DECORATE and len(a) >= 2 and a[1] == DEC_DESCRIPTOR_SET:
                self.set_of[a[0]] = a[2]
            elif x.op == OP_DECORATE and len(a) >= 3 and a[1] == DEC_BINDING:
                self.binding_of[a[0]] = a[2]
            elif x.op == OP_DECORATE and len(a) >= 3 and a[1] == DEC_BUILTIN:
                self.builtin_of[a[0]] = a[2]
        for x in self.ins:
            if x.op == OP_MEMBER_DECORATE and len(x.args) >= 4 and x.args[2] == DEC_BUILTIN:
                self.member_builtin[(x.args[0], x.args[1])] = x.args[3]
        self.pointee = {tid: t[1][1] for tid, t in self.types.items() if t[0] == 'ptr'}

    def sanitize_float_constants(self):
        """Clamp NaN/Inf float literals.

        naga's WGSL backend cannot spell NaN or Inf as a literal, and its
        validator rejects such a constant. The guest never relies on a NaN
        literal surviving (it is only a sentinel in most cases), so map NaN
        to 0 and +/-Inf to +/-FLT_MAX.
        """
        count = 0
        for x in self.ins:
            if x.op != OP_CONSTANT:
                continue
            t = self.types.get(x.args[0])
            if t is None or t[0] != 'float' or not t[1]:
                continue
            w = t[1][0]
            if w == 16:
                exp, frac, maxpos, signmask = 0x7C00, 0x3FF, 0x7BFE, 0x8000
            elif w == 32:
                # FLT_MAX itself has no short decimal that Tint accepts (its
                # shortest form rounds above the max), so clamp one ulp lower.
                exp, frac, maxpos, signmask = 0x7F800000, 0x7FFFFF, 0x7F7FFFFE, 0x80000000
            else:
                continue
            v = x.args[2]
            if (v & exp) != exp:
                continue                      # finite
            nv = 0 if v & frac else ((v & signmask) | maxpos)
            x.args[2] = nv
            count += 1
        self.report['float_const'] = count

    @staticmethod
    def id_operands(x):
        """(position, id) for the operands that really are ids.

        A few instructions carry literal operands (an extended-instruction
        number, composite indices, a control mask). A small result id can
        collide with such a literal, which must not count as a use.
        """
        for i, v in enumerate(x.args):
            if x.op == OP_LINE and i in (1, 2):
                continue
            if x.op == OP_EXT_INST and i == 3:
                continue
            if x.op == OP_VECTOR_SHUFFLE and i >= 4:
                continue
            if x.op == OP_COMPOSITE_EXTRACT and i >= 2:
                continue
            if x.op == OP_COMPOSITE_INSERT and i >= 4:
                continue
            if x.op == OP_LOOP_MERGE and i == 2:
                continue
            if x.op == OP_SELECTION_MERGE and i == 1:
                continue
            if x.op == OP_SWITCH and i >= 2 and (i - 2) % 2 == 0:
                continue
            yield i, v

    # ---- pass 1: combined images ------------------------------------------
    def split_combined(self):
        combined = {}
        for vid, (tid, sc) in self.vars.items():
            t = self.types.get(tid)
            if not t or t[0] != 'ptr' or sc != SC_UNIFORM_CONSTANT:
                continue
            inner = self.types.get(t[1][1])
            if inner and inner[0] == 'sampled':
                combined[vid] = dict(image_type=inner[1][0], sampled_type=t[1][1])
        if not combined:
            return
        self.type_before = {}
        self.decor_before = []
        new_global, ptr_img, ptr_smp = [], {}, {}
        self.new_global = new_global
        sampler_type = None
        for vid, c in combined.items():
            img_t = c['image_type']
            if img_t not in ptr_img:
                pid = self.new_id()
                ptr_img[img_t] = pid
                self.type_before[id(self.var_instr[vid])] = Instr(
                    OP_TYPE_POINTER, [pid, SC_UNIFORM_CONSTANT, img_t])
            if sampler_type is None:
                sampler_type = self.new_id()
                new_global.append(Instr(OP_TYPE_SAMPLER, [sampler_type]))
            if 'all' not in ptr_smp:
                pid = self.new_id()
                ptr_smp['all'] = pid
                new_global.append(Instr(OP_TYPE_POINTER, [pid, SC_UNIFORM_CONSTANT, sampler_type]))
            smp_var = self.new_id()
            new_global.append(Instr(OP_VARIABLE, [ptr_smp['all'], smp_var, SC_UNIFORM_CONSTANT]))
            setno = self.set_of.get(vid, 0)
            self.sampler_pending[vid] = (smp_var, setno)
            self.vars[vid] = (ptr_img[img_t], SC_UNIFORM_CONSTANT)
            self.var_instr[vid].args[0] = ptr_img[img_t]
            c.update(ptr_type=ptr_img[img_t], sampler_var=smp_var)
        self.combined = combined
        self.sampler_type = sampler_type

    # ---- pass 1b: every resource into group 0 ------------------------------
    def normalize_bindings(self):
        """WebGPU allows at most 4 bind groups; the translator's Vulkan output
        puts each NVN binding into its own descriptor set. Move every resource
        variable into group 0 with a fresh sequential binding."""
        decs = {}
        for x in self.ins:
            if x.op == OP_DECORATE and len(x.args) >= 2 and x.args[1] in (DEC_DESCRIPTOR_SET, DEC_BINDING):
                decs.setdefault(x.args[0], []).append(x)
        self.decor_before = getattr(self, 'decor_before', [])
        entries = []
        for vid in decs:
            entries.append((self.set_of.get(vid, 0), self.binding_of.get(vid, 0), 0, vid))
        for vid, (smp_var, setno) in self.sampler_pending.items():
            entries.append((setno, 0x7FFFFFFF, 1, smp_var))
        entries.sort()
        self.resources = []
        kind_of = {}
        for vid, (tid, sc) in self.vars.items():
            pointee = self.pointee.get(tid)
            kind_of[vid] = self.types.get(pointee, ('other',))[0] if pointee else 'other'
        for new_binding, (old_set, old_binding, order, vid) in enumerate(entries):
            for x in decs.get(vid, ()):
                x.args[2] = 0 if x.args[1] == DEC_DESCRIPTOR_SET else new_binding
            kind = kind_of.get(vid, 'sampler' if order else 'other')
            for cv, (smp_var, setno) in self.sampler_pending.items():
                if smp_var == vid:
                    kind = 'sampler'
                    self.report['added_bindings'][str(cv)] = dict(group=0, binding=new_binding,
                                                                  kind='sampler')
            self.resources.append(dict(var=vid, old_set=old_set, old_binding=old_binding,
                                       group=0, binding=new_binding, kind=kind))
        for vid, (smp_var, setno) in self.sampler_pending.items():
            self.decor_before.append(Instr(OP_DECORATE, [smp_var, DEC_DESCRIPTOR_SET, 0]))
            self.decor_before.append(Instr(OP_DECORATE, [smp_var, DEC_BINDING,
                                                         next(r['binding'] for r in self.resources
                                                              if r['var'] == smp_var)]))
        self.report['resources'] = self.resources

    # ---- pass 2: drop gl_PerVertex PointSize writes ------------------------
    def strip_point_size(self):
        struct_of_var = {}
        for vid, (tid, sc) in self.vars.items():
            pointee = self.pointee.get(tid)
            if pointee is not None and any(k[0] == pointee for k in self.member_builtin):
                struct_of_var[vid] = pointee
        if not struct_of_var:
            return
        chains, chain_objs = {}, []
        for x in self.ins:
            if x.op not in (OP_ACCESS_CHAIN, OP_IN_BOUNDS_ACCESS_CHAIN) or len(x.args) < 4:
                continue
            base, first = x.args[2], x.args[3]
            struct = struct_of_var.get(base)
            if struct is None or self.member_builtin.get((struct, self.consts.get(first))) != BUILTIN_POINT_SIZE:
                continue
            chains[x.args[1]] = True
            chain_objs.append(x)
        if not chains:
            return
        # Only ids can be used inside a function body; before the first
        # OpFunction the same integers appear as Capability/ExecutionModel
        # enumerants, so scanning the whole module gives false positives.
        first_fn = next((k for k, x in enumerate(self.ins) if x.op == OP_FUNCTION), len(self.ins))
        uses = {}
        for x in self.ins[first_fn:]:
            for idx, operand in self.id_operands(x):
                if operand in chains and not (x.op in (OP_ACCESS_CHAIN, OP_IN_BOUNDS_ACCESS_CHAIN) and idx == 1):
                    uses.setdefault(operand, set()).add(x.op)
        unknown = {c: ops for c, ops in uses.items() if ops - {OP_STORE, OP_LOAD}}
        if unknown:
            self.report['point_size'] = 'unhandled use'
            return
        # gl_PerVertex is the vertex output block: a shader that reads
        # gl_PointSize back reads what it stored. WGSL has no such builtin,
        # so reads become 1.0 (the value a point must carry) and the stores
        # and chains are dropped.
        self.point_size_reads = {}
        for x in self.ins[first_fn:]:
            if x.op == OP_LOAD and len(x.args) == 3 and x.args[2] in chains:
                self.point_size_reads[x.args[1]] = x.args[0]
        drop_store = set()
        for x in self.ins:
            if x.op == OP_STORE and x.args[0] in chains:
                drop_store.add(id(x))
        self.drop_ids = {id(x) for x in chain_objs} | drop_store
        self.ins = [x for x in self.ins if id(x) not in self.drop_ids]
        self.report['point_size'] = len(drop_store)
        self.report['point_size_reads'] = len(self.point_size_reads)

    # ---- pass 2b: storage images need a format ----------------------------
    def fix_storage_image_format(self):
        """WGSL storage textures must declare a format; Ryujinx leaves it
        Unknown when the guest's NVN image format was not known at translation
        time. Pick the single-channel format matching the sampled type (the
        NVN texture state, Phase C3, can refine it)."""
        formats = {'float': 3, 'int': 24}     # R32f, R32i
        count = 0
        for x in self.ins:
            if x.op != OP_TYPE_IMAGE or len(x.args) < 8:
                continue
            sampled, fmt = x.args[6], x.args[7]
            if sampled != 2 or fmt != 0:
                continue
            t = self.types.get(x.args[1])
            if t is None:
                continue
            if t[0] == 'float':
                new = 3
            elif t[0] == 'int':
                new = 24 if (len(t[1]) > 1 and t[1][1]) else 33
            else:
                continue
            x.args[7] = new
            count += 1
        self.report['image_format'] = count

    # ---- pass 3: builtins WGSL cannot name --------------------------------
    def strip_builtin_zero(self, builtin, label):
        """Replace every read of a builtin input with zero and drop its
        variable. gl_PointCoord is undefined for triangle rasterisation and
        gl_BaseInstance has no WebGPU equivalent; BOTW's draws use neither
        (base instance is 0)."""
        targets = {v for v, b in self.builtin_of.items() if b == builtin and v in self.vars}
        if not targets:
            return
        chains = {x.args[1]: x for x in self.ins
                  if x.op in (OP_ACCESS_CHAIN, OP_IN_BOUNDS_ACCESS_CHAIN)
                  and len(x.args) >= 3 and x.args[2] in targets}
        first_fn = next((k for k, x in enumerate(self.ins) if x.op == OP_FUNCTION), len(self.ins))
        uses = {}
        for x in self.ins[first_fn:]:
            for idx, operand in self.id_operands(x):
                if operand in chains and not (x.op in (OP_ACCESS_CHAIN, OP_IN_BOUNDS_ACCESS_CHAIN) and idx == 1):
                    uses.setdefault(operand, set()).add(x.op)
        if any(ops - {OP_LOAD} for ops in uses.values()):
            self.report[label] = 'unhandled use'
            return
        drop = set()
        for x in self.ins:
            if x.op == OP_LOAD and len(x.args) == 3 and (x.args[2] in targets or x.args[2] in chains):
                if not self.zero_const(x.args[0], x.args[1]):
                    self.report[label] = 'unrepresentable type'
                    return
                drop.add(id(x))
                self.report[label] += 1
        drop |= {id(x) for x in chains.values()}
        self.ins = [x for x in self.ins if id(x) not in drop
                    and not (x.op == OP_VARIABLE and x.args[1] in targets)
                    and not (x.op in (OP_DECORATE, OP_NAME) and x.args and x.args[0] in targets)]
        for x in self.ins:
            if x.op == OP_ENTRY_POINT:
                s = interface_start(x.args)
                x.args = x.args[:s] + [v for v in x.args[s:] if v not in targets]

    # ---- constants ---------------------------------------------------------
    def prepare_constants(self):
        self.new_consts = []
        self.zero_f = self.one_f = None
        self.ftype = next((tid for tid, t in self.types.items()
                           if t[0] == 'float' and t[1] and t[1][0] == 32), None)
        if self.ftype is not None:
            self.zero_f = self.new_id()
            self.one_f = self.new_id()
            self.new_consts += [Instr(OP_CONSTANT, [self.ftype, self.zero_f, 0]),
                                Instr(OP_CONSTANT, [self.ftype, self.one_f, 0x3F800000])]

    def zero_const(self, type_id, result_id):
        """Module-scope zero constant of `type_id` defining `result_id`."""
        t = self.types.get(type_id)
        if t is None:
            return False
        if t[0] in ('float', 'int'):
            self.new_consts.append(Instr(OP_CONSTANT, [type_id, result_id, 0]))
            return True
        if t[0] == 'vector':
            comp, count = t[1][0], t[1][1]
            parts = []
            for _ in range(count):
                pid = self.new_id()
                if not self.zero_const(comp, pid):
                    return False
                parts.append(pid)
            self.new_consts.append(Instr(OP_CONSTANT_COMPOSITE, [type_id, result_id, *parts]))
            return True
        return False

    def scalar_const(self, type_id, result_id, value):
        """Module-scope constant defining `result_id` (used where an
        instruction is replaced, so the id stays defined)."""
        self.new_consts.append(Instr(OP_CONSTANT, [type_id, result_id, value]))

    def vec2_const(self, type_id, result_id, which):
        c = self.one_f if which == 'one' else self.zero_f
        self.new_consts.append(Instr(OP_CONSTANT_COMPOSITE, [type_id, result_id, c, c]))

    # ---- rewrite -----------------------------------------------------------
    def rewrite(self):
        out = []
        for x in self.ins:
            if id(x) in getattr(self, 'type_before', {}):
                out.append(self.type_before[id(x)])
            a = x.args
            if x.op == OP_LOAD and len(a) == 3 and a[2] in self.combined:
                c = self.combined[a[2]]
                img_tmp, smp_tmp = self.new_id(), self.new_id()
                out.append(Instr(OP_LOAD, [c['image_type'], img_tmp, a[2]]))
                out.append(Instr(OP_LOAD, [self.sampler_type, smp_tmp, c['sampler_var']]))
                out.append(Instr(OP_SAMPLED_IMAGE, [a[0], a[1], img_tmp, smp_tmp]))
                self.report['loads'] += 1
            elif x.op == OP_LOAD and len(a) == 3 and a[2] in getattr(self, 'point_size_reads', {}):
                self.scalar_const(a[0], a[1], 0x3F800000)
                self.report['point_size_reads'] += 1
            elif x.op == OP_LOAD and len(a) == 3 and a[2] in getattr(self, 'strip_vars', ()):
                self.vec2_const(a[0], a[1], 'zero')
                self.report['point_coord'] += 1
            elif x.op == OP_IS_NAN:
                out.append(Instr(OP_FUNORD_NOT_EQUAL, [a[0], a[1], a[2], a[2]]))
                self.report['isnan'] += 1
            elif x.op == OP_IMAGE_QUERY_LOD:
                self.vec2_const(a[0], a[1], 'zero')
                self.report['lod'] += 1
            else:
                out.append(x)
        self.ins = out

    def finish(self):
        ins = list(self.ins)
        first_type = next((k for k, x in enumerate(ins) if x.op in TYPE_OPS), len(ins))
        ins[first_type:first_type] = getattr(self, 'decor_before', [])
        first_fn = next((k for k, x in enumerate(ins) if x.op == OP_FUNCTION), len(ins))
        pre = (getattr(self, 'new_global', []) + getattr(self, 'new_consts', []))
        if pre:
            ins[first_fn:first_fn] = pre
        self.header[3] = self.bound
        return self.header, ins


def transform(data):
    """Returns (spirv_bytes, report). Raises ValueError on unreadable input."""
    header, ins = decode(data)
    t = Transformer(header, ins)
    t.scan()
    t.sanitize_float_constants()
    t.prepare_constants()
    t.split_combined()
    t.fix_storage_image_format()
    t.normalize_bindings()
    t.strip_point_size()
    t.strip_builtin_zero(BUILTIN_POINT_COORD, 'point_coord')
    t.strip_builtin_zero(BUILTIN_BASE_INSTANCE, 'base_instance')
    t.rewrite()
    header, ins = t.finish()
    t.report['combined'] = len(getattr(t, 'combined', {}))
    return encode(header, ins), t.report


if __name__ == '__main__':
    import sys, json
    data, rep = transform(open(sys.argv[1], 'rb').read())
    open(sys.argv[2], 'wb').write(data)
    print(json.dumps(rep))
