#!/usr/bin/env python3
"""gen_spmd_intrin.py: writes src/runtime/runtime_lanes.h, the lane layer
(runtime.h's "Lanes" vocabulary: GS_V, GS_VM, gs_v<op>) in x86 intrinsics,
the default for MSVC, which has no vector extensions, and for gcc on x86-64,
and for clang under -DGS_SPMD_INTRIN=1.

    python scripts/gen_spmd_intrin.py            # rewrite the header
    python scripts/gen_spmd_intrin.py --check    # fail if it is stale

Then regenerate src/runtime_inline.h (`goose --gen-runtime-header`) and
rebuild the compiler, which embeds the runtime's text.

The header holds one block per register width (GS_VBITS 128: SSE2, 256:
AVX2, 512: AVX-512 F/BW/DQ/VL), each a static force-inlined function per
operation, element type T and lane unit U, named gs_x<V>_<op>_<T>_<U>, and
the gs_v<op> macros pick one by GS_VBITS. A vector is the registers of its
lanes: one register, the low part of a 128-bit one where its lanes fill
less, or a struct of several (GS_V(i64, 32) under AVX2 is two __m256i). A
mask under SSE2 and AVX2 is a register of the unit's width, all ones or zero
per lane; under AVX-512 a mask register (__mmask<lanes>).

Adding an operation: a function gen_<op>(lv, ...) that writes its C through
lv.fn() and returns the name, an entry in OPS (which T it takes, whether
signed and unsigned share it), and the gs_v macro in DISPATCH. The register
level primitives (Reg) and the lane-width changes (resize, chunk, concat)
are there to build on; slow() writes a lane-by-lane fallback from a C
expression over one lane, which any (T, U) the vector code does not cover
can take.
"""
import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "src" / "runtime" / "runtime_lanes.h"

TYPES = ["i8", "u8", "i16", "u16", "i32", "u32", "i64", "u64", "f32", "f64"]
INTS = TYPES[:8]
BITS = {"i8": 8, "u8": 8, "i16": 16, "u16": 16, "i32": 32, "u32": 32, "i64": 64, "u64": 64,
        "f32": 32, "f64": 64}
CT = {"i8": "int8_t", "u8": "uint8_t", "i16": "int16_t", "u16": "uint16_t", "i32": "int32_t",
      "u32": "uint32_t", "i64": "int64_t", "u64": "uint64_t", "f32": "float", "f64": "double"}
UNITS = [8, 16, 32, 64]
LEVELS = [128, 256, 512]


def kind(T):
    return "f" if T[0] == "f" else T[0]   # "s" is spelled "i"


def isf(T):
    return T[0] == "f"


def isu(T):
    return T[0] == "u"


def ut(T):
    return "u" + str(BITS[T])


def it(T):
    return "i" + str(BITS[T])


def pfx(rb):
    return {128: "_mm", 256: "_mm256", 512: "_mm512"}[rb]


def ireg(rb):
    return f"__m{rb}i"


def regtype(rb, T):
    if not isf(T):
        return ireg(rb)
    return f"__m{rb}" if BITS[T] == 32 else f"__m{rb}d"


def fsuf(T):
    return "ps" if BITS[T] == 32 else "pd"


def kmt(lanes):
    """The mask register type for this many lanes."""
    return f"__mmask{max(8, lanes)}"


def mask_lanes(n):
    return f"0x{(1 << n) - 1:x}ull" if n < 64 else "~0ull"


class Lay:
    """How L lanes of B bits sit in registers at level V: n registers of rb
    bits, or the low bytes of one 128-bit register (partial)."""

    def __init__(self, V, B, L):
        self.B, self.L = B, L
        self.bytes = L * B // 8
        if self.bytes <= 16:
            self.rb, self.n = 128, 1
        else:
            self.rb = min(V, self.bytes * 8)
            self.n = self.bytes * 8 // self.rb
        self.partial = self.bytes * 8 < self.rb
        self.lpr = min(L, self.rb // B)       # lanes per register
        self.rbytes = min(self.bytes, self.rb // 8)   # bytes per register in use


class Body:
    def __init__(self):
        self.lines = []
        self.k = 0

    def __call__(self, line):
        self.lines.append(line)

    def tmp(self, ctype, expr):
        self.k += 1
        name = f"t{self.k}"
        self.lines.append(f"{ctype} {name} = {expr};")
        return name


class Level:
    def __init__(self, V):
        self.V = V
        self.sse41 = V >= 256          # SSSE3, SSE4.1, SSE4.2, AVX, AVX2
        self.k = V == 512              # AVX-512 F, BW, DQ, VL: masks in mask registers
        self.p = f"gs_x{V}_"
        # The functions of each unit apart (a program compiles only its
        # units'), and the register helpers every unit shares (None).
        self.unit = None
        self.buckets = {None: []}
        self.done = {}

    @property
    def out(self):
        return [f for k in [None] + UNITS for f in self.buckets.get(k, [])]

    def put(self, text, common):
        self.buckets.setdefault(None if common else self.unit, []).append(text)

    # -- functions --------------------------------------------------------

    def fn(self, name, ret, params, body, slow=False, common=False):
        """Writes one function once, and returns its name.

        C compiler bug workaround [msvc-vzeroupper-return]
        (test/cc_bugs/README.md): a function that is not inlined hands back
        a vector wider than 128 bits through a pointer (<name>_o), and the
        function of the operation's name is an inlined one around it. MSVC
        19.44 and 19.51, building without /arch:AVX2, which is how a
        version of a function is built there, end such a function with a
        vzeroupper after its result is in ymm0 where the function also
        calls something, and the caller gets the low 128 bits."""
        if name in self.done:
            return name
        attr = f"GS_X{self.V}_SLOW" if slow else f"GS_X{self.V}_F"
        lines = body.lines if isinstance(body, Body) else body
        if slow and self.V >= 256 and ret != "void":
            stored = [re.sub(r"\breturn (.+);$", r"{ *gs_o = \1; return; }", l) for l in lines]
            assert all("return " not in l or "*gs_o = " in l for l in stored), name
            text = f"{attr} void {name}_o({', '.join([f'{ret} *gs_o'] + list(params))}) {{\n"
            text += "".join(f"    {l}\n" for l in stored)
            text += "}\n"
            args = ", ".join(["&gs_r"] + [re.search(r"(\w+)$", q).group(1) for q in params])
            text += f"GS_X{self.V}_F {ret} {name}({', '.join(params) or 'void'}) {{\n"
            text += f"    {ret} gs_r;\n    {name}_o({args});\n    return gs_r;\n}}\n"
        else:
            text = f"{attr} {ret} {name}({', '.join(params) or 'void'}) {{\n"
            text += "".join(f"    {l}\n" for l in lines)
            text += "}\n"
        self.put(text, common)
        self.done[name] = True
        return name

    def alias(self, name, target, params=None):
        """name as a macro: another function's name, or with params an
        expression over them."""
        if name not in self.done:
            self.put(f"#define {name}{'(' + ', '.join(params) + ')' if params else ''} {target}\n", False)
            self.done[name] = True
        return name

    # -- types ------------------------------------------------------------

    def lay(self, T, U):
        return Lay(self.V, BITS[T], self.V // U)

    def struct(self, rb, T, n):
        tag = "i" if not isf(T) else ("f" if BITS[T] == 32 else "d")
        return f"{self.p}s{rb}{tag}x{n}"

    def vt(self, T, U):
        return f"{self.p}v_{T}_{U}"

    def mt(self, U):
        return f"{self.p}m_{U}"

    def typedefs(self):
        out = []
        structs = {}
        for U in UNITS:
            for T in TYPES:
                ly = self.lay(T, U)
                rt = regtype(ly.rb, T)
                if ly.n > 1:
                    s = self.struct(ly.rb, T, ly.n)
                    if s not in structs:
                        structs[s] = f"typedef struct {{ {rt} {', '.join(f'r{k}' for k in range(ly.n))}; }} {s};\n"
                    rt = s
                out.append(f"typedef {rt} {self.vt(T, U)};\n")
            out.append(f"typedef {kmt(self.V // U) if self.k else ireg(self.V)} {self.mt(U)};\n")
        return "".join(structs.values()) + "".join(out)

    def regs(self, T, U, x):
        ly = self.lay(T, U)
        return [x] if ly.n == 1 else [f"{x}.r{k}" for k in range(ly.n)]

    def ret(self, b, T, U, exprs):
        ly = self.lay(T, U)
        assert len(exprs) == ly.n, (T, U, len(exprs), ly.n)
        if ly.n == 1:
            b(f"return {exprs[0]};")
        else:
            b(f"{self.vt(T, U)} r;")
            for k, e in enumerate(exprs):
                b(f"r.r{k} = {e};")
            b("return r;")

    def name(self, op, *args):
        return self.p + "_".join([op] + [str(a) for a in args])


# --- register primitives ------------------------------------------------------

class Reg:
    """Operations on one register of rb bits holding lanes of T."""

    def __init__(self, lv, rb, T):
        self.lv, self.rb, self.T = lv, rb, T
        self.B = BITS[T]
        self.p = pfx(rb)
        self.si = f"si{rb}"
        self.f = isf(T)
        self.e = fsuf(T) if self.f else f"epi{self.B}"

    # casts between the float and integer views of a register
    def toi(self, x):
        return f"{self.p}_cast{self.e}_si{self.rb}({x})" if self.f else x

    def fromi(self, x):
        return f"{self.p}_castsi{self.rb}_{self.e}({x})" if self.f else x

    def zero(self):
        return f"{self.p}_setzero_{self.e if self.f else self.si}()"

    def set1(self, v):
        if self.f:
            return f"{self.p}_set1_{self.e}({v})"
        c = {8: "char", 16: "short", 32: "int", 64: "long long"}[self.B]
        if self.B == 64:
            return f"{self.p}_set1_epi64{'' if self.rb == 512 else 'x'}(({c})({v}))"
        return f"{self.p}_set1_{self.e}(({c})({v}))"

    def fsplat(self, v):
        """A float register of v in every lane where v may be a +0.0 the C
        compiler knows (GS_XFSPLAT_* in the header)."""
        return f"GS_XFSPLAT_{self.e.upper()}{self.rb}({v})"

    def ones(self):
        return f"{self.p}_set1_epi32(-1)"

    def iand(self, a, b):
        return f"{self.p}_and_{self.si}({a}, {b})"

    def ior(self, a, b):
        return f"{self.p}_or_{self.si}({a}, {b})"

    def ixor(self, a, b):
        return f"{self.p}_xor_{self.si}({a}, {b})"

    def iandn(self, a, b):   # ~a & b
        return f"{self.p}_andnot_{self.si}({a}, {b})"

    def lanes_const(self, vals):
        """A register of these lane values, from 32-bit pieces."""
        n = self.rb // self.B
        if self.f:
            vals = list(vals) + [0] * (n - len(vals))
            return f"{self.p}_setr_{self.e}({', '.join(repr(float(v)) + ('f' if self.B == 32 else '') for v in vals)})"
        vals = list(vals) + [0] * (n - len(vals))
        data = bytearray()
        for v in vals:
            data += (v & ((1 << self.B) - 1)).to_bytes(self.B // 8, "little")
        words = [int.from_bytes(data[i:i + 4], "little") for i in range(0, len(data), 4)]
        ws = [str(w - (1 << 32) if w >= 1 << 31 else w) for w in words]
        return f"{self.p}_setr_epi32({', '.join(ws)})"

    def add(self, a, b):
        return f"{self.p}_add_{self.e}({a}, {b})"

    def sub(self, a, b):
        return f"{self.p}_sub_{self.e}({a}, {b})"

    def mul(self, a, b):
        if self.f or self.B == 16 or (self.B == 32 and self.lv.sse41) or (self.B == 64 and self.lv.k):
            return f"{self.p}_mullo_{self.e}({a}, {b})" if not self.f else f"{self.p}_mul_{self.e}({a}, {b})"
        return f"{self.helper_mul()}({a}, {b})"

    def helper_mul(self):
        lv, p, r = self.lv, self.p, ireg(self.rb)
        name = lv.name(f"r{self.rb}mul", self.B)
        b = Body()
        if self.B == 8:
            m = Reg(lv, self.rb, "i16")
            b(f"{r} e = {m.mul('a', 'b')};")
            b(f"{r} o = {m.mul(f'{p}_srli_epi16(a, 8)', f'{p}_srli_epi16(b, 8)')};")
            b(f"return {self.ior(self.iand('e', m.set1(255)), f'{p}_slli_epi16(o, 8)')};")
        elif self.B == 32:   # SSE2
            b(f"{r} e = {p}_mul_epu32(a, b);")
            b(f"{r} o = {p}_mul_epu32({p}_srli_epi64(a, 32), {p}_srli_epi64(b, 32));")
            b(f"return {p}_unpacklo_epi32({p}_shuffle_epi32(e, 0x08), {p}_shuffle_epi32(o, 0x08));")
        else:
            b(f"{r} lo = {p}_mul_epu32(a, b);")
            b(f"{r} c = {p}_add_epi64({p}_mul_epu32({p}_srli_epi64(a, 32), b), "
              f"{p}_mul_epu32(a, {p}_srli_epi64(b, 32)));")
            b(f"return {p}_add_epi64(lo, {p}_slli_epi64(c, 32));")
        return lv.fn(name, r, [f"{r} a", f"{r} b"], b, common=True)

    # Compares: the lanes' mask at this width, an integer register (SSE2,
    # AVX2) or a mask register (AVX-512).
    def cmp(self, op, a, b):
        lv, p = self.lv, self.p
        if lv.k:
            if self.f:
                pred = {"lt": "_CMP_LT_OQ", "le": "_CMP_LE_OQ", "gt": "_CMP_GT_OQ", "ge": "_CMP_GE_OQ",
                        "eq": "_CMP_EQ_OQ", "ne": "_CMP_NEQ_UQ"}[op]
                return f"{p}_cmp_{self.e}_mask({a}, {b}, {pred})"
            pred = {"lt": "_MM_CMPINT_LT", "le": "_MM_CMPINT_LE", "gt": "_MM_CMPINT_NLE",
                    "ge": "_MM_CMPINT_NLT", "eq": "_MM_CMPINT_EQ", "ne": "_MM_CMPINT_NE"}[op]
            return f"{p}_cmp_ep{'u' if isu(self.T) else 'i'}{self.B}_mask({a}, {b}, {pred})"
        if self.f:
            if self.rb == 128:
                return f"_mm_cast{self.e}_si128(_mm_cmp{op if op != 'ne' else 'neq'}_{self.e}({a}, {b}))"
            pred = {"lt": "_CMP_LT_OQ", "le": "_CMP_LE_OQ", "gt": "_CMP_GT_OQ", "ge": "_CMP_GE_OQ",
                    "eq": "_CMP_EQ_OQ", "ne": "_CMP_NEQ_UQ"}[op]
            return f"{p}_cast{self.e}_si{self.rb}({p}_cmp_{self.e}({a}, {b}, {pred}))"
        if op in ("eq", "ne"):
            e = self.eq(a, b)
            return e if op == "eq" else self.ixor(e, self.ones())
        if isu(self.T):   # unsigned order is the signed order with the top bits flipped
            s = self.set1({8: "0x80", 16: "0x8000", 32: "0x80000000u", 64: "0x8000000000000000ull"}[self.B])
            a, b = self.ixor(a, s), self.ixor(b, s)
        if op == "gt":
            return self.gt(a, b)
        if op == "lt":
            return self.gt(b, a)
        if op == "le":
            return self.ixor(self.gt(a, b), self.ones())
        return self.ixor(self.gt(b, a), self.ones())

    def eq(self, a, b):
        if self.B < 64 or self.lv.sse41:
            return f"{self.p}_cmpeq_{self.e}({a}, {b})"
        name = self.lv.name("r128eq64")
        bd = Body()
        bd("__m128i e = _mm_cmpeq_epi32(a, b);")
        bd("return _mm_and_si128(e, _mm_shuffle_epi32(e, 0xb1));")
        return f"{self.lv.fn(name, '__m128i', ['__m128i a', '__m128i b'], bd, common=True)}({a}, {b})"

    def gt(self, a, b):   # signed
        if self.B < 64 or self.lv.sse41:
            return f"{self.p}_cmpgt_{self.e}({a}, {b})"
        name = self.lv.name("r128gt64")
        bd = Body()
        bd("__m128i s = _mm_set_epi32(0, (int)0x80000000u, 0, (int)0x80000000u);")
        bd("__m128i x = _mm_xor_si128(a, s), y = _mm_xor_si128(b, s);")
        bd("__m128i g = _mm_cmpgt_epi32(x, y), e = _mm_cmpeq_epi32(x, y);")
        bd("return _mm_or_si128(_mm_shuffle_epi32(g, 0xf5), "
           "_mm_and_si128(_mm_shuffle_epi32(e, 0xf5), _mm_shuffle_epi32(g, 0xa0)));")
        return f"{self.lv.fn(name, '__m128i', ['__m128i a', '__m128i b'], bd, common=True)}({a}, {b})"

    def blend(self, m, a, b):
        """a where the lane's mask (at this width) is set, b elsewhere."""
        lv, p = self.lv, self.p
        if lv.k:
            return f"{p}_mask_blend_{self.e}({m}, {b}, {a})"
        if lv.sse41:
            if self.f:
                return f"{p}_blendv_{self.e}({b}, {a}, {self.fromi(m)})"
            return f"{p}_blendv_epi8({b}, {a}, {m})"
        return self.fromi(self.ior(self.iand(m, self.toi(a)), self.iandn(m, self.toi(b))))


# --- lane width changes -----------------------------------------------------

def chunk(lv, b, regs, rb, o, c):
    """The c bytes at byte offset o of a value held in registers of rb bits,
    at the bottom of a 128-bit register (c <= 16) or a 256-bit one (32)."""
    i, o2 = divmod(o, rb // 8)
    r = regs[i]
    if c == 32:
        assert rb == 512 or (rb == 256 and o2 == 0), (rb, o, c)
        if rb == 256:
            return r
        return f"_mm512_castsi512_si256({r})" if o2 == 0 else f"_mm512_extracti64x4_epi64({r}, 1)"
    lane, s = divmod(o2, 16)
    if rb == 128:
        x = r
    elif rb == 256:
        x = f"_mm256_castsi256_si128({r})" if lane == 0 else f"_mm256_extracti128_si256({r}, 1)"
    else:
        x = f"_mm512_castsi512_si128({r})" if lane == 0 else f"_mm512_extracti32x4_epi32({r}, {lane})"
    if s:
        x = f"_mm_srli_si128({x}, {s})"
    return x


def concat(lv, b, pieces, p, out):
    """Pieces of p bytes each (in 128- or 256-bit registers), in lane order,
    joined into the registers of the layout `out`."""
    want = out.rbytes
    while p < want:
        nxt = []
        for k in range(0, len(pieces), 2):
            x, y = pieces[k], pieces[k + 1]
            if p < 16:
                nxt.append(b.tmp("__m128i", f"_mm_unpacklo_epi{8 * p}({x}, {y})"))
            elif p == 16:
                nxt.append(b.tmp("__m256i", f"_mm256_inserti128_si256(_mm256_castsi128_si256({x}), {y}, 1)"))
            else:
                nxt.append(b.tmp("__m512i", f"_mm512_inserti64x4(_mm512_castsi256_si512({x}), {y}, 1)"))
        pieces, p = nxt, p * 2
    assert len(pieces) == out.n, (len(pieces), out.n, p, want)
    return pieces


def widen(lv, b, regs, lin, B2, mode, instr=None):
    """Integer registers of layout lin, lanes of B1 bits, as lanes of B2 >
    B1 bits: sign- or zero-extended ("sext", "zext"), or a mask's lanes
    ("mask"). instr(chunk, rb_out) replaces the extension, for a conversion
    that widens (f32 to f64, i32 to f64)."""
    B1 = lin.B
    lout = Lay(lv.V, B2, lin.L)
    f = B2 // B1
    out = []
    for j in range(lout.n):
        c = lout.rbytes // f
        x = chunk(lv, b, regs, lin.rb, j * c, c)
        if instr:
            out.append(instr(x, lout.rb))
        elif lv.sse41:
            out.append(f"{pfx(lout.rb)}_cvtep{'u' if mode == 'zext' else 'i'}{B1}_epi{B2}({x})")
        else:
            x = b.tmp("__m128i", x)
            B = B1
            while B < B2:
                ext = x if mode == "mask" else "_mm_setzero_si128()" if mode == "zext" else \
                    f"_mm_cmpgt_epi{B}(_mm_setzero_si128(), {x})"
                x = b.tmp("__m128i", f"_mm_unpacklo_epi{B}({x}, {ext})")
                B *= 2
            out.append(x)
    return out


def narrow_pair(lv, b, x, y, B1, mode, rb):
    """Two registers of rb bits, lanes of B1 bits, halved into one: SSE2 and
    AVX2's packs. None where this level has no pairing."""
    if lv.k:
        return None
    p = pfx(rb)
    if mode == "mask":
        r = f"{p}_packs_epi{16 if B1 == 16 else 32}({x}, {y})"
    elif B1 == 16:
        m = Reg(lv, rb, "i16").set1(255)
        r = f"{p}_packus_epi16({p}_and_si{rb}({x}, {m}), {p}_and_si{rb}({y}, {m}))"
    elif B1 == 32:
        if rb == 128 and not lv.sse41:
            r = f"_mm_packs_epi32(_mm_srai_epi32(_mm_slli_epi32({x}, 16), 16), _mm_srai_epi32(_mm_slli_epi32({y}, 16), 16))"
        else:
            m = Reg(lv, rb, "i32").set1(65535)
            r = f"{p}_packus_epi32({p}_and_si{rb}({x}, {m}), {p}_and_si{rb}({y}, {m}))"
    else:
        r = (f"{p}_castps_si{rb}({p}_shuffle_ps({p}_castsi{rb}_ps({x}), {p}_castsi{rb}_ps({y}), 0x88))")
    if rb == 256:
        r = f"_mm256_permute4x64_epi64({r}, 0xd8)"
    return b.tmp(ireg(rb), r)


def narrow(lv, b, regs, lin, B2, mode, instr=None):
    """Integer registers of layout lin, lanes of B1 bits, as lanes of B2 <
    B1 bits: the low bits ("trunc"), or a mask's lanes ("mask").
    instr(reg, rb_in) -> (piece, bytes) replaces the truncation of one
    register, for a conversion that narrows (f64 to f32)."""
    B1 = lin.B
    lout = Lay(lv.V, B2, lin.L)
    f = B1 // B2
    if not instr and f == 2 and lin.n >= 2 and not lv.k:
        return [narrow_pair(lv, b, regs[k], regs[k + 1], B1, mode, lin.rb) for k in range(0, lin.n, 2)]
    pieces = []
    p = lin.rbytes // f
    for r in regs:
        if instr:
            x, p = instr(r, lin.rb)
        elif lv.k:
            x = f"{pfx(lin.rb)}_cvtepi{B1}_epi{B2}({r})"
        elif lv.sse41:
            per = 16 // f    # bytes each 128-bit lane keeps
            ctl = []
            for lane in range(lin.rb // 128):
                for e in range(16 // (B1 // 8)):
                    for t in range(B2 // 8):
                        ctl.append(e * (B1 // 8) + t)
                ctl += [-128] * (16 - per)
            if lin.rb == 128:
                x = f"_mm_shuffle_epi8({r}, _mm_setr_epi8({', '.join(map(str, ctl))}))"
            else:
                y = b.tmp("__m256i", f"_mm256_shuffle_epi8({r}, _mm256_setr_epi8({', '.join(map(str, ctl))}))")
                x = f"_mm_unpacklo_epi{8 * per}(_mm256_castsi256_si128({y}), _mm256_extracti128_si256({y}, 1))"
        else:
            x = r
            B = B1
            while B > B2:
                if mode == "mask":
                    x = b.tmp("__m128i", f"_mm_packs_epi{16 if B == 16 else 32}({x}, {x})")
                elif B == 16:
                    t = b.tmp("__m128i", f"_mm_and_si128({x}, _mm_set1_epi16(255))")
                    x = b.tmp("__m128i", f"_mm_packus_epi16({t}, {t})")
                elif B == 32:
                    t = b.tmp("__m128i", f"_mm_srai_epi32(_mm_slli_epi32({x}, 16), 16)")
                    x = b.tmp("__m128i", f"_mm_packs_epi32({t}, {t})")
                else:
                    x = b.tmp("__m128i", f"_mm_shuffle_epi32({x}, 0x08)")
                B //= 2
        pieces.append(b.tmp("__m256i" if p == 32 else "__m128i", x))
    return concat(lv, b, pieces, p, lout)


def resize(lv, b, regs, lin, B2, mode):
    if B2 == lin.B:
        return list(regs)
    if B2 > lin.B:
        return widen(lv, b, regs, lin, B2, mode)
    return narrow(lv, b, regs, lin, B2, "mask" if mode == "mask" else "trunc")


# --- masks -----------------------------------------------------------------

def m_to_t(lv, b, U, T, m):
    """The mask m of unit U as one mask per register of T: lanes of T's
    width, or mask registers."""
    L = lv.V // U
    lt = Lay(lv.V, BITS[T], L)
    if lv.k:
        out = []
        for k in range(lt.n):
            off = k * lt.lpr
            out.append(f"({kmt(lt.lpr)})({m} >> {off})" if off else f"({kmt(lt.lpr)}){m}")
        return out
    return resize(lv, b, [m], Lay(lv.V, U, L), BITS[T], "mask")


def t_to_m(lv, b, T, U, tms):
    """Masks per register of T (from compares) as one mask of unit U."""
    L = lv.V // U
    lt = Lay(lv.V, BITS[T], L)
    if lv.k:
        mt = kmt(L)
        if lt.n == 1:
            if lt.partial or lt.lpr < 8:
                return f"({mt})((uint64_t){tms[0]} & {mask_lanes(L)})"
            return f"({mt}){tms[0]}"
        parts = [f"((uint64_t){x} << {k * lt.lpr})" if k else f"(uint64_t){x}" for k, x in enumerate(tms)]
        return f"({mt})({' | '.join(parts)})"
    tms = [b.tmp(ireg(lt.rb), x) for x in tms]
    return resize(lv, b, tms, lt, U, "mask")[0]


# --- operations --------------------------------------------------------------

def vparams(lv, T, U, names):
    return [f"{lv.vt(T, U)} {n}" for n in names]


def elementwise(lv, op, T, U, nargs, prim):
    ly = lv.lay(T, U)
    names = "abc"[:nargs]
    b = Body()
    regs = [lv.regs(T, U, n) for n in names]
    lv.ret(b, T, U, [prim(*[r[k] for r in regs]) for k in range(ly.n)])
    return lv.fn(lv.name(op, T, U), lv.vt(T, U), vparams(lv, T, U, names), b)


def gen_splat(lv, T, U):
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    b = Body()
    # x may be a zero the C compiler knows, whatever it is to Goose.
    s = r.fsplat("x") if isf(T) else r.set1("x")
    if ly.n == 1:
        b(f"return {s};")
    else:
        x = b.tmp(regtype(ly.rb, T), s)
        lv.ret(b, T, U, [x] * ly.n)
    return lv.fn(lv.name("splat", T, U), lv.vt(T, U), [f"{CT[T]} x"], b)


def gen_const(lv, T, U):
    """gs_vconst: a literal that is not zero at T in every lane, as set1."""
    if not isf(T):
        return lv.alias(lv.name("const", T, U), lv.need("splat", T, U))
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    b = Body()
    if ly.n == 1:
        b(f"return {r.set1('x')};")
    else:
        x = b.tmp(regtype(ly.rb, T), r.set1("x"))
        lv.ret(b, T, U, [x] * ly.n)
    return lv.fn(lv.name("const", T, U), lv.vt(T, U), [f"{CT[T]} x"], b)


def gen_zero(lv, T, U):
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    b = Body()
    zero = r.fsplat("0.0f" if BITS[T] == 32 else "0.0") if isf(T) else r.zero()
    lv.ret(b, T, U, [zero] * ly.n)
    return lv.fn(lv.name("zero", T, U), lv.vt(T, U), [], b)


def gen_iota(lv, T, U):
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    b = Body()
    lv.ret(b, T, U, [r.lanes_const(range(k * ly.lpr, (k + 1) * ly.lpr)) for k in range(ly.n)])
    return lv.fn(lv.name("iota", T, U), lv.vt(T, U), [], b)


def gen_lin(lv, T, U):
    """Lane l holding b + l * s, wrapping at T."""
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    rt = regtype(ly.rb, T)
    b = Body()
    io = r.lanes_const(range(ly.lpr))
    b(f"{rt} d = s == 1 ? {io} : {r.mul(io, r.set1(f'({CT[T]})s'))};")
    lv.ret(b, T, U, [r.add(r.set1(f"({CT[T]})(b + {k * ly.lpr}u * s)" if k else f"({CT[T]})b"), "d")
                     for k in range(ly.n)])
    return lv.fn(lv.name("lin", T, U), lv.vt(T, U), ["uint64_t b", "uint64_t s"], b)


def gen_lin2f(lv, F, U):
    L = lv.V // U
    l32, l64 = lv.need("lin", "i32", U), lv.need("lin", "i64", U)
    c32, c64 = lv.need("conv", "i32", F, U), lv.need("conv", "i64", F, U)
    b = Body()
    b("if (b >= -2147483647 - 1 && b <= 2147483647 && "
      f"b + ({L} - 1) * s >= -2147483647 - 1 && b + ({L} - 1) * s <= 2147483647)")
    b(f"    return {c32}({l32}((uint64_t)b, (uint64_t)s));")
    b(f"return {c64}({l64}((uint64_t)b, (uint64_t)s));")
    return lv.fn(lv.name("lin2f", F, U), lv.vt(F, U), ["int64_t b", "int64_t s"], b)


# masks

def gen_mfalse(lv, U):
    return lv.fn(lv.name("mfalse", U), lv.mt(U), [],
                 [f"return ({lv.mt(U)})0;" if lv.k else f"return {pfx(lv.V)}_setzero_si{lv.V}();"])


def gen_mtrue(lv, U):
    L = lv.V // U
    return lv.fn(lv.name("mtrue", U), lv.mt(U), [],
                 [f"return ({lv.mt(U)}){mask_lanes(L)};" if lv.k else f"return {pfx(lv.V)}_set1_epi32(-1);"])


def gen_msplat(lv, U):
    L = lv.V // U
    if lv.k:
        body = [f"return ({lv.mt(U)})(c ? {mask_lanes(L)} : 0);"]
    else:
        body = [f"return {Reg(lv, lv.V, 'i' + str(U)).set1('-(int)(c != 0)')};"]
    return lv.fn(lv.name("msplat", U), lv.mt(U), ["int c"], body)


def gen_mbin(lv, op, U):
    p, V = pfx(lv.V), lv.V
    if lv.k:
        e = {"mand": "a & b", "mor": "a | b", "mxor": "a ^ b", "mandn": "a & ~b"}[op]
    else:
        e = {"mand": f"{p}_and_si{V}(a, b)", "mor": f"{p}_or_si{V}(a, b)", "mxor": f"{p}_xor_si{V}(a, b)",
             "mandn": f"{p}_andnot_si{V}(b, a)"}[op]
    mt = lv.mt(U)
    return lv.fn(lv.name(op, U), mt, [f"{mt} a", f"{mt} b"], [f"return ({mt})({e});" if lv.k else f"return {e};"])


def gen_mnot(lv, U):
    mt = lv.mt(U)
    if lv.k:
        body = [f"return ({mt})~a;"]
    else:
        body = [f"return {pfx(lv.V)}_xor_si{lv.V}(a, {pfx(lv.V)}_set1_epi32(-1));"]
    return lv.fn(lv.name("mnot", U), mt, [f"{mt} a"], body)


def gen_msel(lv, U):
    mt, p, V = lv.mt(U), pfx(lv.V), lv.V
    if lv.k:
        body = [f"return ({mt})((a & m) | (b & ~m));"]
    elif lv.sse41:
        body = [f"return {p}_blendv_epi8(b, a, m);"]
    else:
        body = [f"return {p}_or_si{V}({p}_and_si{V}(m, a), {p}_andnot_si{V}(m, b));"]
    return lv.fn(lv.name("msel", U), mt, [f"{mt} m", f"{mt} a", f"{mt} b"], body)


def gen_any(lv, U):
    mt = lv.mt(U)
    if lv.k:
        body = ["return m != 0;"]
    elif lv.V == 256:
        body = ["return !_mm256_testz_si256(m, m);"]
    else:
        body = ["return _mm_movemask_epi8(m) != 0;"]
    return lv.fn(lv.name("any", U), "int", [f"{mt} m"], body)


def gen_mbits(lv, U):
    """Lane l's bit at bit l."""
    mt = lv.mt(U)
    if lv.k:
        body = ["return (uint64_t)m;"]
    elif U == 8:
        body = [f"return (uint64_t)(uint32_t){pfx(lv.V)}_movemask_epi8(m);"]
    elif U == 32:
        body = [f"return (uint64_t){pfx(lv.V)}_movemask_ps({pfx(lv.V)}_castsi{lv.V}_ps(m));"]
    elif U == 64:
        body = [f"return (uint64_t){pfx(lv.V)}_movemask_pd({pfx(lv.V)}_castsi{lv.V}_pd(m));"]
    elif lv.V == 128:
        body = ["return (uint64_t)_mm_movemask_epi8(_mm_packs_epi16(m, _mm_setzero_si128()));"]
    else:
        body = ["return (uint64_t)_mm_movemask_epi8(_mm_packs_epi16(_mm256_castsi256_si128(m), "
                "_mm256_extracti128_si256(m, 1)));"]
    return lv.fn(lv.name("mbits", U), "uint64_t", [f"{mt} m"], body)


# arithmetic

def gen_bin(lv, op, T, U):
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    if op in ("and", "or", "xor"):
        f = {"and": r.iand, "or": r.ior, "xor": r.ixor}[op]
    else:
        f = {"add": r.add, "sub": r.sub, "mul": r.mul, "div": lambda a, b: f"{r.p}_div_{r.e}({a}, {b})"}[op]
    return elementwise(lv, op, T, U, 2, f)


def gen_div(lv, T, U):
    """A float's quotient; an integer's (which the lowering divides with
    gs_vdivk and gs_vdivl, whose checks this lacks) lane by lane."""
    if isf(T):
        return gen_bin(lv, "div", T, U)
    return slow(lv, "div", T, U, {"a": (T, "v"), "b": (T, "v")}, f"ra[l] = ({CT[T]})(aa[l] / ba[l]);")


def gen_neg(lv, T, U):
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    if isf(T):
        z = "-0.0f" if BITS[T] == 32 else "-0.0"
        return elementwise(lv, "neg", T, U, 1, lambda a: f"{r.p}_xor_{r.e}({a}, {r.set1(z)})")
    return elementwise(lv, "neg", T, U, 1, lambda a: r.sub(r.zero(), a))


def gen_not(lv, T, U):
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    return elementwise(lv, "not", T, U, 1, lambda a: r.ixor(a, r.ones()))


def slow(lv, op, T, U, params, expr, ret=None, pre=(), args=None, rettype=None):
    """A lane-by-lane version: each named vector parameter spilled to an
    array, expr (over a, b ... [l] and the scalars) computed per lane."""
    L = lv.V // U
    rt = ret or T
    b = Body()
    st = {}
    for name, (PT, kindp) in params.items():
        if kindp == "v":
            b(f"{CT[PT]} {name}a[{L}];")
            st[name] = lv.need("store", PT, U)
    b(f"{CT[rt]} ra[{L}];")
    for line in pre:
        b(line)
    for name in st:
        b(f"{st[name]}({name}a, {name});")
    b(f"for (int l = 0; l < {L}; l++) {expr}")
    b(f"return {lv.need('load', rt, U)}(ra);")
    ps = []
    for name, (PT, kindp) in params.items():
        ps.append(f"{lv.vt(PT, U)} {name}" if kindp == "v" else f"{PT} {name}")
    return lv.fn(lv.name(op, *(args or [T, U])), rettype or lv.vt(rt, U), ps, b, slow=True)


def shift_lane(op, T):
    B = BITS[T]
    if op == "shl":
        return f"ra[l] = ({CT[T]})(({CT[ut(T)]})aa[l] << (na[l] & {B - 1}));"
    return f"ra[l] = ({CT[T]})(aa[l] >> (na[l] & {B - 1}));"


def gen_shift(lv, op, T, U):
    """a << n, a >> n, the count taken modulo T's width: a variable shift
    where the level has one, else a shift by one count where every lane has
    the same, else lane by lane."""
    ly = lv.lay(T, U)
    B = BITS[T]
    r = Reg(lv, ly.rb, T)
    p = r.p
    sra = op == "shr" and not isu(T)
    ins = {"shl": "sll", "shr": "sra" if sra else "srl"}[op]
    var = (lv.sse41 and (B == 32 or (B == 64 and not sra))) or (lv.k and B >= 16)
    if var:
        cnt = r.set1(B - 1)
        return elementwise(lv, op, T, U, 2, lambda a, n: f"{p}_{ins}v_epi{B}({a}, {r.iand(n, cnt)})")
    sl = slow(lv, op + "l", T, U, {"a": (T, "v"), "n": (T, "v")}, shift_lane(op, T))
    b = Body()
    nr = lv.regs(T, U, "n")
    ar = lv.regs(T, U, "a")
    x0 = f"_mm_cvtsi128_si{64 if B == 64 else 32}({chunk(lv, b, nr, ly.rb, 0, 16)})"
    b(f"{CT[T]} c0 = ({CT[T]}){x0};")
    b(f"{regtype(ly.rb, T)} cs = {r.set1('c0')};")
    if lv.k:
        same = " && ".join(f"({p}_cmp_epi{B}_mask({n}, cs, _MM_CMPINT_NE) & {mask_lanes(ly.lpr)}) == 0"
                           for n in nr)
    else:
        mm = "_mm_movemask_epi8" if ly.rb == 128 else "_mm256_movemask_epi8"
        full = (1 << ly.rbytes) - 1
        same = " && ".join(f"((unsigned)({mm}({r.eq(n, 'cs')}) & 0x{full:x}u)) == 0x{full:x}u" for n in nr)
    b(f"if (!({same})) return {sl}(a, n);")
    b(f"__m128i c = _mm_cvtsi32_si128((int)(c0 & {B - 1}));")
    if B >= 16 and not (sra and B == 64 and not lv.k):
        lv.ret(b, T, U, [f"{p}_{ins}_epi{B}({a}, c)" for a in ar])
    elif B == 64:   # arithmetic, without AVX-512: the logical shift, sign bits restored
        s = b.tmp(regtype(ly.rb, T), f"{p}_srl_epi64({r.set1('0x8000000000000000ull')}, c)")
        lv.ret(b, T, U, [f"{p}_sub_epi64({p}_xor_{r.si}({p}_srl_epi64({a}, c), {s}), {s})" for a in ar])
    else:   # 8 bits: as 16, the bits from the neighbouring lane masked off
        if op == "shl":
            k = b.tmp(regtype(ly.rb, T), r.set1("(uint8_t)(0xff << (c0 & 7))"))
            lv.ret(b, T, U, [r.iand(f"{p}_sll_epi16({a}, c)", k) for a in ar])
        else:
            k = b.tmp(regtype(ly.rb, T), r.set1("(uint8_t)(0xff >> (c0 & 7))"))
            if not sra:
                lv.ret(b, T, U, [r.iand(f"{p}_srl_epi16({a}, c)", k) for a in ar])
            else:
                s = b.tmp(regtype(ly.rb, T), r.set1("(uint8_t)(0x80 >> (c0 & 7))"))
                lv.ret(b, T, U, [f"{p}_sub_epi8({r.ixor(r.iand(f'{p}_srl_epi16({a}, c)', k), s)}, {s})" for a in ar])
    return lv.fn(lv.name(op, T, U), lv.vt(T, U), vparams(lv, T, U, "an"), b)


def gen_divk(lv, T, U):
    """a / d for a d the compiler has seen is neither 0 nor -1 (and usually a
    constant, which the inlined tests below fold): a shift for a power of
    two; for lanes of up to 32 bits the quotient of the doubles, which is
    exact (an error under half an ulp cannot carry a quotient below 2^53 to
    the next integer, which is at least 1/|d| away); lane by lane else."""
    B = BITS[T]
    ly = lv.lay(T, U)
    ct, uct = CT[T], CT[ut(T)]
    b = Body()
    if B >= 16:
        r = Reg(lv, ly.rb, T)
        p = r.p
        b(f"if (d > 0 && (d & (d - 1)) == 0) {{")
        b("    int k = 0;")
        b(f"    while ((({uct})d >> k) != 1) k++;")
        b("    {")
        b("    __m128i c = _mm_cvtsi32_si128(k);")
        ar = lv.regs(T, U, "a")
        if isu(T):
            exprs = [f"{p}_srl_epi{B}({a}, c)" for a in ar]
        else:
            # Toward zero: a negative lane biased by d - 1 first.
            b(f"    __m128i cb = _mm_cvtsi32_si128({B} - k);")
            exprs = []
            for i, a in enumerate(ar):
                sgn = f"{p}_srai_epi{B}({a}, {B - 1})" if (B < 64 or lv.k) else r.gt(r.zero(), a)
                tv = b.tmp(regtype(ly.rb, T), f"{p}_add_epi{B}({a}, {p}_srl_epi{B}({sgn}, cb))")
                if B < 64 or lv.k:
                    exprs.append(f"{p}_sra_epi{B}({tv}, c)")
                else:
                    s = b.tmp(regtype(ly.rb, T), f"{p}_srl_epi64({r.set1('0x8000000000000000ull')}, c)")
                    exprs.append(f"{p}_sub_epi64({r.ixor(f'{p}_srl_epi64({tv}, c)', s)}, {s})")
        lines = Body()
        lv.ret(lines, T, U, exprs)
        for l in lines.lines:
            b("    " + l)
        b("    }")
        b("}")
    if B <= 32:
        x = lv.need("conv", T, "f64", U)
        dv = lv.need("div", "f64", U)
        sp = lv.need("splat", "f64", U)
        # Every quotient fits an i32: a u32's reaches 2^31 only for d = 1, a
        # power of two.
        b(f"{lv.vt('f64', U)} q = {dv}({x}(a), {sp}((double)d));")
        b(f"return {lv.need('conv', 'i32', T, U)}({lv.need('cvtt', 'f64', U)}(q));")
    else:
        sl = slow(lv, "divkl", T, U, {"a": (T, "v"), "d": (ct, "s")}, f"ra[l] = ({ct})(aa[l] / d);")
        b(f"return {sl}(a, d);")
    return lv.fn(lv.name("divk", T, U), lv.vt(T, U), [f"{lv.vt(T, U)} a", f"{ct} d"], b)


def gen_modk(lv, T, U):
    """a - (a / d) * d, and for a signed T the Euclidean remainder: |d| added
    to a negative one."""
    ct, uct = CT[T], CT[ut(T)]
    b = Body()
    r = f"{lv.need('sub', T, U)}(a, {lv.need('mul', T, U)}({lv.need('divk', T, U)}(a, d), {lv.need('splat', T, U)}(d)))"
    if isu(T):
        b(f"return {r};")
    else:
        b(f"{lv.vt(T, U)} r = {r};")
        b(f"{ct} q = ({ct})(d < 0 ? ({uct})(0u - ({uct})d) : ({uct})d);")
        b(f"return {lv.need('sel', T, U)}({lv.need('gt', T, U)}({lv.need('zero', T, U)}(), r), "
          f"{lv.need('add', T, U)}(r, {lv.need('splat', T, U)}(q)), r);")
    return lv.fn(lv.name("modk", T, U), lv.vt(T, U), [f"{lv.vt(T, U)} a", f"{ct} d"], b)


def gen_divl(lv, op, T, U):
    """Lane by lane for the lanes of m, each checked as the scalar operation
    checks it."""
    L = lv.V // U
    b = Body()
    b(f"{CT[T]} aa[{L}], ba[{L}], ra[{L}];")
    b(f"uint64_t mb = {lv.need('mbits', U)}(m);")
    b(f"{lv.need('store', T, U)}(aa, a);")
    b(f"{lv.need('store', T, U)}(ba, b);")
    if op == "modl" and not isu(T):
        b("int64_t t = 0;")
        b("(void)t;")
        e = f"gs_mod_{T}(t, aa[l], ba[l], f, ln)"
    else:
        e = f"gs_{'div' if op == 'divl' else 'mod'}_{T}(aa[l], ba[l], f, ln)"
    b(f"for (int l = 0; l < {L}; l++) ra[l] = (mb >> l) & 1 ? ({CT[T]}){e} : 0;")
    b(f"return {lv.need('load', T, U)}(ra);")
    return lv.fn(lv.name(op, T, U), lv.vt(T, U),
                 vparams(lv, T, U, "ab") + [f"{lv.mt(U)} m", "const char *f", "int ln"], b, slow=True)


def gen_fmod(lv, T, U):
    return slow(lv, "fmod", T, U, {"a": (T, "v"), "b": (T, "v")},
                f"ra[l] = {'fmodf' if BITS[T] == 32 else 'fmod'}(aa[l], ba[l]);")


def gen_cmp(lv, op, T, U):
    # a < b is b > a and a <= b is b >= a, NaN included; without mask
    # registers an integer's >= and != are the complements of < and ==.
    if op in ("lt", "le"):
        return lv.alias(lv.name(op, T, U), f"{lv.need('gt' if op == 'lt' else 'ge', T, U)}(b, a)", "ab")
    if not lv.k and not isf(T) and op in ("ge", "ne"):
        x = f"{lv.need('gt', T, U)}(b, a)" if op == "ge" else f"{lv.need('eq', T, U)}(a, b)"
        return lv.alias(lv.name(op, T, U), f"{lv.need('mnot', U)}({x})", "ab")
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    b = Body()
    tms = [r.cmp(op, x, y) for x, y in zip(lv.regs(T, U, "a"), lv.regs(T, U, "b"))]
    b(f"return {t_to_m(lv, b, T, U, tms)};")
    return lv.fn(lv.name(op, T, U), lv.mt(U), vparams(lv, T, U, "ab"), b)


def gen_sel(lv, T, U):
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    b = Body()
    tms = m_to_t(lv, b, U, T, "m")
    lv.ret(b, T, U, [r.blend(m, x, y) for m, x, y in zip(tms, lv.regs(T, U, "a"), lv.regs(T, U, "b"))])
    return lv.fn(lv.name("sel", T, U), lv.vt(T, U), [f"{lv.mt(U)} m"] + vparams(lv, T, U, "ab"), b)


def gen_m2i(lv, T, U):
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    b = Body()
    tms = m_to_t(lv, b, U, T, "m")
    if lv.k:
        lv.ret(b, T, U, [f"{r.p}_maskz_set1_epi{BITS[T]}({m}, 1)" for m in tms])
    else:
        lv.ret(b, T, U, [r.iand(m, r.set1(1)) for m in tms])
    return lv.fn(lv.name("m2i", T, U), lv.vt(T, U), [f"{lv.mt(U)} m"], b)


def gen_i2m(lv, T, U):
    return lv.fn(lv.name("i2m", T, U), lv.mt(U), vparams(lv, T, U, "x"),
                 [f"return {lv.need('ne', T, U)}(x, {lv.need('zero', T, U)}());"])


def gen_load(lv, T, U):
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    b = Body()
    if ly.partial:
        if ly.bytes == 8:
            x = "_mm_loadl_epi64((const __m128i *)p)"
        else:
            c = "uint32_t" if ly.bytes == 4 else "uint16_t"
            b(f"{c} w;")
            b(f"memcpy(&w, p, {ly.bytes});")
            x = "_mm_cvtsi32_si128((int)w)"
        lv.ret(b, T, U, [r.fromi(x)])
    else:
        step = ly.rb // 8
        q = "(const char *)p" if ly.n > 1 else "p"
        def at(k):
            return f"{q} + {k * step}" if k else "p"
        if r.f:
            lv.ret(b, T, U, [f"{r.p}_loadu_{r.e}((const {CT[T]} *)({at(k)}))" for k in range(ly.n)])
        elif ly.rb == 512:
            lv.ret(b, T, U, [f"_mm512_loadu_si512((const void *)({at(k)}))" for k in range(ly.n)])
        else:
            lv.ret(b, T, U, [f"{r.p}_loadu_si{ly.rb}((const {ireg(ly.rb)} *)({at(k)}))" for k in range(ly.n)])
    return lv.fn(lv.name("load", T, U), lv.vt(T, U), ["const void *p"], b)


def gen_store(lv, T, U):
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    b = Body()
    vs = lv.regs(T, U, "v")
    if ly.partial:
        x = r.toi(vs[0])
        if ly.bytes == 8:
            b(f"_mm_storel_epi64((__m128i *)p, {x});")
        else:
            c = "uint32_t" if ly.bytes == 4 else "uint16_t"
            b(f"{c} w = ({c})_mm_cvtsi128_si32({x});")
            b(f"memcpy(p, &w, {ly.bytes});")
    else:
        step = ly.rb // 8
        for k, v in enumerate(vs):
            at = f"(char *)p + {k * step}" if k else "p"
            if r.f:
                b(f"{r.p}_storeu_{r.e}(({CT[T]} *)({at}), {v});")
            elif ly.rb == 512:
                b(f"_mm512_storeu_si512((void *)({at}), {v});")
            else:
                b(f"{r.p}_storeu_si{ly.rb}(({ireg(ly.rb)} *)({at}), {v});")
    return lv.fn(lv.name("store", T, U), "void", ["void *p", f"{lv.vt(T, U)} v"], b)


def inside(L):
    return f"(uint64_t)b < (uint64_t)n && (uint64_t)(n - b) >= {L}u"


def gen_load_m(lv, T, U):
    L = lv.V // U
    b = Body()
    ld = lv.need("load", T, U)
    b(f"{CT[T]} ra[{L}];")
    b(f"if ({inside(L)}) return {ld}((const {CT[T]} *)p + b);")
    b(f"gs_xlanes_ld(ra, p, b, {lv.need('mbits', U)}(m), {L}, sizeof(ra[0]));")
    b(f"return {ld}(ra);")
    return lv.fn(lv.name("load_m", T, U), lv.vt(T, U), ["const void *p", "int64_t b", "int64_t n", f"{lv.mt(U)} m"], b)


def gen_store_m(lv, T, U):
    L = lv.V // U
    b = Body()
    ld, st = lv.need("load", T, U), lv.need("store", T, U)
    b(f"{CT[T]} va[{L}];")
    b(f"if ({inside(L)}) {{")
    b(f"    {CT[T]} *q = ({CT[T]} *)p + b;")
    b(f"    {st}(q, {lv.need('sel', T, U)}(m, v, {ld}(q)));")
    b("    return;")
    b("}")
    b(f"{st}(va, v);")
    b(f"gs_xlanes_st(p, b, va, {lv.need('mbits', U)}(m), {L}, sizeof(va[0]));")
    return lv.fn(lv.name("store_m", T, U), "void",
                 ["void *p", "int64_t b", "int64_t n", f"{lv.mt(U)} m", f"{lv.vt(T, U)} v"], b)


def gen_idxlin_m(lv, U):
    L = lv.V // U
    b = Body()
    b(f"if (!({inside(L)})) gs_xidx_m(b, n, {lv.need('mbits', U)}(m), {L}, f, ln);")
    return lv.fn(lv.name("idxlin_m", U), "void", ["int64_t b", "int64_t n", f"{lv.mt(U)} m",
                                                  "const char *f", "int ln"], b)


# conversions

def i64_to_f64(lv, rb, x, signed):
    """One register's 64-bit integers as doubles, rounded once: the high
    and low halves are exact doubles, and their sum rounds."""
    if lv.k:
        return f"{pfx(rb)}_cvtep{'i' if signed else 'u'}64_pd({x})"
    name = lv.name(f"r{rb}{'i' if signed else 'u'}64f64")
    p, si, r = pfx(rb), f"si{rb}", Reg(lv, rb, "i64")
    b = Body()
    b(f"{ireg(rb)} lo = {p}_or_{si}({p}_and_{si}(x, {r.set1('0xffffffffu')}), {r.set1('0x4330000000000000ull')});")
    # hi and lo are 2^84 + (the high half, biased by 2^31 if signed) * 2^32 and
    # 2^52 + the low half as doubles; the constants are their offsets' bits.
    if signed:
        b(f"{ireg(rb)} hi = {p}_or_{si}({p}_xor_{si}({p}_srli_epi64(x, 32), {r.set1('0x80000000u')}), "
          f"{r.set1('0x4530000000000000ull')});")
        k = "0x4530000080000000ull"   # 2^84 + 2^63
    else:
        b(f"{ireg(rb)} hi = {p}_or_{si}({p}_srli_epi64(x, 32), {r.set1('0x4530000000000000ull')});")
        k = "0x4530000000000000ull"   # 2^84
    b(f"return {p}_add_pd({p}_sub_pd({p}_castsi{rb}_pd(hi), {p}_castsi{rb}_pd({r.set1(k)})), "
      f"{p}_sub_pd({p}_castsi{rb}_pd(lo), {p}_castsi{rb}_pd({r.set1('0x4330000000000000ull')})));")
    return f"{lv.fn(name, f'__m{rb}d', [f'{ireg(rb)} x'], b, common=True)}({x})"


def u32_to_f32(lv, rb, x):
    if lv.k:
        return f"{pfx(rb)}_cvtepu32_ps({x})"
    name = lv.name(f"r{rb}u32f32")
    p, r = pfx(rb), Reg(lv, rb, "i32")
    b = Body()
    b(f"__m{rb} hi = {p}_cvtepi32_ps({p}_srli_epi32(x, 16));")
    b(f"__m{rb} lo = {p}_cvtepi32_ps({p}_and_si{rb}(x, {r.set1(65535)}));")
    b(f"return {p}_add_ps({p}_mul_ps(hi, {p}_set1_ps(65536.0f)), lo);")
    return f"{lv.fn(name, f'__m{rb}', [f'{ireg(rb)} x'], b, common=True)}({x})"


def gen_conv(lv, F, T, U):
    """As C converts each lane: between integer widths, integer to float,
    between the floats; a float to an integer lane by lane (the compiler
    converts those with gs_vf2i)."""
    name = lv.name("conv", F, T, U)
    if F == T or (not isf(F) and not isf(T) and BITS[F] == BITS[T]):
        return lv.alias(name, "(x)", "x")
    if isu(T) and not isf(F):   # the same bits as the signed type's
        return lv.alias(name, lv.need("conv", F, it(T), U))
    lf, lt = lv.lay(F, U), lv.lay(T, U)
    b = Body()
    xs = lv.regs(F, U, "x")
    if not isf(F) and not isf(T):
        lv.ret(b, T, U, resize(lv, b, xs, lf, BITS[T], "zext" if isu(F) else "sext"))
    elif isf(F) and isf(T):
        if BITS[F] < BITS[T]:
            def ins(c, rb):
                return f"{pfx(rb)}_cvtps_pd({'_mm_castsi128_ps' if rb <= 256 else '_mm256_castsi256_ps'}({c}))"
            lv.ret(b, T, U, widen(lv, b, [Reg(lv, lf.rb, F).toi(x) for x in xs], lf, 64, "", ins))
        else:
            def ins(r, rb):
                y = f"{pfx(rb)}_cvtpd_ps({r})"
                return (f"_mm256_castps_si256({y})", 32) if rb == 512 else (f"_mm_castps_si128({y})", rb // 16)
            pcs = narrow(lv, b, xs, lf, 32, "", ins)
            lv.ret(b, T, U, [Reg(lv, lt.rb, T).fromi(x) for x in pcs])
    elif not isf(F):
        B = BITS[F]
        if BITS[T] == 32:
            if B == 64:
                if not lv.k:
                    return slow(lv, "conv", T, U, {"x": (F, "v")}, f"ra[l] = ({CT[T]})xa[l];", args=[F, T, U])
                def ins(r, rb):
                    y = f"{pfx(rb)}_cvtep{'u' if isu(F) else 'i'}64_ps({r})"
                    return (f"_mm256_castps_si256({y})", 32) if rb == 512 else (f"_mm_castps_si128({y})", rb // 16)
                pcs = narrow(lv, b, xs, lf, 32, "", ins)
                lv.ret(b, T, U, [Reg(lv, lt.rb, T).fromi(x) for x in pcs])
            elif F == "u32":
                lv.ret(b, T, U, [u32_to_f32(lv, lf.rb, x) for x in xs])
            else:
                if F != "i32":
                    b(f"{lv.vt('i32', U)} y = {lv.need('conv', F, 'i32', U)}(x);")
                ys = lv.regs("i32", U, "y" if F != "i32" else "x")
                lv.ret(b, T, U, [f"{pfx(lv.lay('i32', U).rb)}_cvtepi32_ps({y})" for y in ys])
        else:
            if B == 64:
                lv.ret(b, T, U, [i64_to_f64(lv, lf.rb, x, not isu(F)) for x in xs])
            else:
                if F == "u32":
                    ys, l32 = xs, lf
                    if lv.k:
                        def ins(c, rb):
                            return f"{pfx(rb)}_cvtepu32_pd({c})"
                    else:
                        def ins(c, rb):
                            return (f"{pfx(rb)}_add_pd({pfx(rb)}_cvtepi32_pd(_mm_xor_si128({c}, "
                                    f"_mm_set1_epi32((int)0x80000000u))), {pfx(rb)}_set1_pd(2147483648.0))")
                else:
                    if F != "i32":
                        b(f"{lv.vt('i32', U)} y = {lv.need('conv', F, 'i32', U)}(x);")
                        ys = lv.regs("i32", U, "y")
                    else:
                        ys = xs
                    l32 = lv.lay("i32", U)

                    def ins(c, rb):
                        return f"{pfx(rb)}_cvtepi32_pd({c})"
                lv.ret(b, T, U, widen(lv, b, ys, l32, 64, "", ins))
    else:
        return slow(lv, "conv", F, U, {"x": (F, "v")}, f"ra[l] = ({CT[T]})xa[l];", ret=T, args=[F, T, U])
    return lv.fn(name, lv.vt(T, U), [f"{lv.vt(F, U)} x"], b)


def gen_cvtt(lv, F, U):
    """The float lanes truncated to i32 by the hardware's conversion: right
    for every lane within i32."""
    lf = lv.lay(F, U)
    r = Reg(lv, lf.rb, F)
    b = Body()
    xs = lv.regs(F, U, "x")
    if BITS[F] == 32:
        ys = [f"{r.p}_cvttps_epi32({x})" for x in xs]
    else:
        def ins(x, rb):
            y = f"{pfx(rb)}_cvttpd_epi32({x})"
            return (y, 32) if rb == 512 else (y, rb // 16)
        ys = narrow(lv, b, xs, lf, 32, "", ins)
    lv.ret(b, "i32", U, ys)
    return lv.fn(lv.name("cvtt", F, U), lv.vt("i32", U), [f"{lv.vt(F, U)} x"], b)


def gen_f2i(lv, F, T, U):
    """A float to the integer T as `as` converts it (gs_f2iwrap): the
    hardware's conversion where every lane is within i32, whose low bits are
    T's, and lane by lane where one is not."""
    if isu(T):   # the same bits as the signed type's
        return lv.alias(lv.name("f2i", F, T, U), lv.need("f2i", F, it(T), U))
    lf = lv.lay(F, U)
    L = lv.V // U
    r = Reg(lv, lf.rb, F)
    b = Body()
    xs = lv.regs(F, U, "x")
    lo, hi = ("-2147483648.0f", "2147483648.0f") if BITS[F] == 32 else ("-2147483648.0", "2147483648.0")
    b(f"{regtype(lf.rb, F)} lo = {r.set1(lo)}, hi = {r.set1(hi)};")
    conds = []
    for k, x in enumerate(xs):
        n = lf.lpr
        full = (1 << n) - 1
        if lv.k:
            conds.append(f"(({r.cmp('ge', x, 'lo')} & {r.cmp('lt', x, 'hi')}) & 0x{full:x}u) == 0x{full:x}u")
        else:
            if lf.rb == 128:
                both = f"_mm_and_{r.e}(_mm_cmpge_{r.e}({x}, lo), _mm_cmplt_{r.e}({x}, hi))"
            else:
                both = f"{r.p}_and_{r.e}({r.p}_cmp_{r.e}({x}, lo, _CMP_GE_OQ), {r.p}_cmp_{r.e}({x}, hi, _CMP_LT_OQ))"
            conds.append(f"({r.p}_movemask_{r.e}({both}) & 0x{full:x}) == 0x{full:x}")
    b(f"if ({' && '.join(conds)}) return {lv.need('conv', 'i32', T, U)}({lv.need('cvtt', F, U)}(x));")
    sl = slow(lv, "f2il", F, U, {"x": (F, "v")}, f"ra[l] = ({CT[T]})gs_f2iwrap((double)xa[l]);",
              ret=T, args=[F, T, U])
    b(f"return {sl}(x);")
    return lv.fn(lv.name("f2i", F, T, U), lv.vt(T, U), [f"{lv.vt(F, U)} x"], b)


# lanes one at a time

def gen_get(lv, T, U):
    L = lv.V // U
    b = Body()
    b(f"{CT[T]} a[{L}];")
    b(f"{lv.need('store', T, U)}(a, v);")
    b("return a[l];")
    return lv.fn(lv.name("get", T, U), CT[T], [f"{lv.vt(T, U)} v", "int l"], b)


def gen_set(lv, T, U):
    """v with lane l x: x blended into the lane an index compare picks.
    C compiler bug workaround [msvc-lane-store] (test/cc_bugs/README.md): not
    through memory, where MSVC since 19.50 at /O2 loses lanes of a vector
    stored to an array, one element written and loaded back, where that runs
    in a loop around a call (the lowering's lane-by-lane calls)."""
    iu = f"i{U}"
    m = f"{lv.need('eq', iu, U)}({lv.need('iota', iu, U)}(), {lv.need('splat', iu, U)}(({CT[iu]})l))"
    return lv.fn(lv.name("set", T, U), lv.vt(T, U), [f"{lv.vt(T, U)} v", "int l", f"{CT[T]} x"],
                 [f"return {lv.need('sel', T, U)}({m}, {lv.need('splat', T, U)}(x), v);"])


def gen_mget(lv, U):
    return lv.fn(lv.name("mget", U), "int", [f"{lv.mt(U)} m", "int l"],
                 [f"return (int)(({lv.need('mbits', U)}(m) >> l) & 1);"])


def gen_mset(lv, U):
    mt = lv.mt(U)
    if lv.k:
        body = [f"return ({mt})(((uint64_t)m & ~(1ull << l)) | ((uint64_t)(c != 0) << l));"]
    else:
        iu = f"i{U}"
        body = [f"{mt} bit = {lv.need('eq', iu, U)}({lv.need('iota', iu, U)}(), {lv.need('splat', iu, U)}(({CT[iu]})l));",
                f"return c ? {lv.need('mor', U)}(m, bit) : {lv.need('mandn', U)}(m, bit);"]
    return lv.fn(lv.name("mset", U), mt, [f"{mt} m", "int l", "int c"], body)


# math's sqrt, abs, floor, ceil and trunc

def round_helper(lv, rb, F, mode):
    """SSE2's floor, ceil and trunc of one register: the magnitude rounded
    by adding and taking away 2^23 (2^52), which leaves an integer and is
    exact, then stepped toward the mode; a magnitude past that is integral
    already, and NaN goes through as it is."""
    B = BITS[F]
    e = fsuf(F)
    name = lv.name(f"r{rb}{mode}", F)
    sfx = "f" if B == 32 else ""
    big = "8388608.0f" if B == 32 else "4503599627370496.0"
    b = Body()
    b(f"__m128{'' if B == 32 else 'd'} sb = _mm_set1_{e}(-0.0{sfx}), one = _mm_set1_{e}(1.0{sfx}), "
      f"big = _mm_set1_{e}({big});")
    rt = f"__m128{'' if B == 32 else 'd'}"
    b(f"{rt} ax = _mm_andnot_{e}(sb, x);")
    b(f"{rt} r = _mm_sub_{e}(_mm_add_{e}(ax, big), big);")
    b(f"{rt} t = _mm_or_{e}(_mm_sub_{e}(r, _mm_and_{e}(_mm_cmpgt_{e}(r, ax), one)), _mm_and_{e}(x, sb));")
    b(f"{rt} small = _mm_cmplt_{e}(ax, big);")
    b(f"t = _mm_or_{e}(_mm_and_{e}(small, t), _mm_andnot_{e}(small, x));")
    if mode == "floor":
        b(f"{rt} s = _mm_cmplt_{e}(x, t);")
        b(f"return _mm_or_{e}(_mm_and_{e}(s, _mm_sub_{e}(t, one)), _mm_andnot_{e}(s, t));")
    elif mode == "ceil":
        b(f"{rt} s = _mm_cmpgt_{e}(x, t);")
        b(f"return _mm_or_{e}(_mm_and_{e}(s, _mm_add_{e}(t, one)), _mm_andnot_{e}(s, t));")
    else:
        b("return t;")
    return lv.fn(name, rt, [f"{rt} x"], b, common=True)


def gen_math(lv, op, T, U):
    ly = lv.lay(T, U)
    r = Reg(lv, ly.rb, T)
    p, e = r.p, r.e
    if op == "sqrt":
        f = lambda a: f"{p}_sqrt_{e}({a})"
    elif op == "abs":
        z = "-0.0f" if BITS[T] == 32 else "-0.0"
        f = lambda a: f"{p}_andnot_{e}({r.set1(z)}, {a})"
    else:
        rm = {"floor": "_MM_FROUND_TO_NEG_INF", "ceil": "_MM_FROUND_TO_POS_INF", "trunc": "_MM_FROUND_TO_ZERO"}[op]
        if lv.k and ly.rb == 512:
            f = lambda a: f"_mm512_roundscale_{e}({a}, {rm} | _MM_FROUND_NO_EXC)"
        elif lv.sse41:
            f = lambda a: f"{p}_round_{e}({a}, {rm} | _MM_FROUND_NO_EXC)"
        else:
            f = lambda a: f"{round_helper(lv, ly.rb, T, op)}({a})"
    return elementwise(lv, op, T, U, 1, f)


def gen_cast(lv, F, T, U):
    """The bits of each lane of F as a T as wide."""
    name = lv.name("cast", F, T, U)
    if F == T or (not isf(F) and not isf(T)):
        return lv.alias(name, "(x)", "x")
    lf = lv.lay(F, U)
    b = Body()
    lv.ret(b, T, U, [Reg(lv, lf.rb, T).fromi(Reg(lv, lf.rb, F).toi(x)) for x in lv.regs(F, U, "x")])
    return lv.fn(name, lv.vt(T, U), [f"{lv.vt(F, U)} x"], b)


def gen_q2f(lv, T, U):
    """An i64 vector as floats: by way of i32 where every lane is one."""
    name = lv.name("q2f", T, U)
    if lv.k:
        return lv.alias(name, lv.need("conv", "i64", T, U))
    b = Body()
    b(f"{lv.vt('i32', U)} n = {lv.need('conv', 'i64', 'i32', U)}(x);")
    b(f"if (!{lv.need('any', U)}({lv.need('ne', 'i64', U)}(x, {lv.need('conv', 'i32', 'i64', U)}(n))))")
    b(f"    return {lv.need('conv', 'i32', T, U)}(n);")
    b(f"return {lv.need('conv', 'i64', T, U)}(x);")
    return lv.fn(name, lv.vt(T, U), [f"{lv.vt('i64', U)} x"], b)


# struct fields and gathers

def offsets(n):
    """i32 byte offsets 0, s, 2s ... of n lanes, in the register a gather of
    that many lanes takes; constants where s is."""
    r = 512 if n == 16 else 256 if n == 8 else 128
    vals = [f"(int)({l} * s)" for l in range(n)] + ["0"] * (r // 32 - n)
    return f"{pfx(r)}_setr_epi32({', '.join(vals)})"


def native_field(lv, T, U):
    ly = lv.lay(T, U)
    return lv.sse41 and BITS[T] in (32, 64) and not ly.partial


def field_gather(lv, T, rb, a, offs, mask=None):
    """One register of lanes of T at byte offsets offs from address a."""
    B = BITS[T]
    e = fsuf(T) if isf(T) else f"epi{B}"
    base = f"(const void *)({a})"
    if rb == 512:
        return f"_mm512_i32gather_{e}({offs}, {base}, 1)"
    ct = {32: "const int *", 64: "const long long *"}[B] if not isf(T) else f"const {CT[T]} *"
    return f"{pfx(rb)}_i32gather_{e}(({ct})({a}), {offs}, 1)"


def field_scatter(lv, T, rb, a, offs, v, k=None):
    B = BITS[T]
    e = fsuf(T) if isf(T) else f"epi{B}"
    if k is None:
        return f"{pfx(rb)}_i32scatter_{e}((void *)({a}), {offs}, {v}, 1);"
    return f"{pfx(rb)}_mask_i32scatter_{e}((void *)({a}), {k}, {offs}, {v}, 1);"


INLINE_LANES = 16   # lane-by-lane memory loops up to this many lanes are inlined
SCATTER = False     # AVX-512's field stores by the scatter instruction


def lane_addr(l):
    return f"(a + {l}u * (uintptr_t)s)"


def field_scalar_loads(lv, T, U):
    """The lanes of a field of 32 or 64 bits as registers built from scalar
    loads (_mm*_setr), which compilers keep in registers; on this machine's
    Zen 5 these beat the gather instruction by constant offsets."""
    ly = lv.lay(T, U)
    B = BITS[T]
    sc = {"f32": "gs_xld32f", "f64": "gs_xld64f"}.get(T, "gs_xld32" if B == 32 else "gs_xld64")
    rb = ly.rb
    n = rb // B
    p = pfx(rb)
    out = []
    for k in range(ly.n):
        ls = [f"{sc}({lane_addr(k * ly.lpr + j)})" for j in range(ly.lpr)]
        ls += (["0.0f"] if T == "f32" else ["0.0"] if T == "f64" else ["0"]) * (n - len(ls))
        if isf(T):
            out.append(f"{p}_setr_{fsuf(T)}({', '.join(ls)})")
        elif B == 32:
            out.append(f"{p}_setr_epi32({', '.join(ls)})")
        elif rb == 128:
            out.append(f"_mm_set_epi64x({ls[1]}, {ls[0]})")
        elif rb == 256:
            out.append(f"_mm256_setr_epi64x({', '.join(ls)})")
        else:
            out.append(f"_mm512_setr_epi64({', '.join(ls)})")
    return out


def field_lane_stores(lv, b, T, U, masked):
    """The lanes of v (32 or 64 bits) stored one at a time from registers:
    each 128-bit quarter extracted, then an element store per lane."""
    ly = lv.lay(T, U)
    B = BITS[T]
    r = Reg(lv, ly.rb, T)
    vs = [b.tmp(ireg(ly.rb), r.toi(v)) for v in lv.regs(T, U, "v")]
    if masked:
        b(f"uint64_t mb = {lv.need('mbits', U)}(m);")
    per = 128 // B
    for k, v in enumerate(vs):
        for q in range(max(1, ly.rbytes // 16)):
            x = b.tmp("__m128i", chunk(lv, b, [v], ly.rb, q * 16, 16))
            for j in range(per):
                l = k * ly.lpr + q * per + j
                if q * per + j >= ly.lpr:
                    break
                if B == 32:
                    e = x if j == 0 else f"_mm_shuffle_epi32({x}, {j * 0x55})"
                    st = f"gs_xst32({lane_addr(l)}, _mm_cvtsi128_si32({e}));"
                else:
                    e = x if j == 0 else f"_mm_unpackhi_epi64({x}, {x})"
                    st = f"_mm_storel_epi64((__m128i *){lane_addr(l)}, {e});"
                b(f"if ((mb >> {l}) & 1) {st}" if masked else st)


def gen_loadf(lv, T, U):
    """The field of T, o bytes into elements of s bytes, of the GS_VW(U)
    elements from b on: a gather by constant offsets under AVX2 and
    AVX-512, registers built from scalar loads under SSE2, for fields of 32
    and 64 bits; a load per lane otherwise."""
    L = lv.V // U
    ly = lv.lay(T, U)
    b = Body()
    b("uintptr_t a = (uintptr_t)p + (uintptr_t)b * (uintptr_t)s + (uintptr_t)o;")
    if BITS[T] in (32, 64) and L <= INLINE_LANES:
        lv.ret(b, T, U, field_scalar_loads(lv, T, U))
        return lv.fn(lv.name("loadf", T, U), lv.vt(T, U), ["const void *p", "int64_t s", "int64_t o", "int64_t b"], b)
    b(f"{{ {CT[T]} ra[{L}];")
    if L <= INLINE_LANES:
        b(f"for (int l = 0; l < {L}; l++) memcpy(&ra[l], (const void *)(a + (uintptr_t)l * (uintptr_t)s), sizeof(ra[0]));")
    else:
        b(f"gs_xlanes_ldf(ra, a, s, ~0ull, {L}, sizeof(ra[0]));")
    b(f"return {lv.need('load', T, U)}(ra); }}")
    return lv.fn(lv.name("loadf", T, U), lv.vt(T, U), ["const void *p", "int64_t s", "int64_t o", "int64_t b"], b)


def gen_loadf_m(lv, T, U):
    L = lv.V // U
    b = Body()
    b(f"{CT[T]} ra[{L}];")
    b(f"if ({inside(L)}) return {lv.need('loadf', T, U)}(p, s, o, b);")
    b(f"gs_xlanes_ldf(ra, (uintptr_t)p + (uintptr_t)b * (uintptr_t)s + (uintptr_t)o, s, "
      f"{lv.need('mbits', U)}(m), {L}, sizeof(ra[0]));")
    b(f"return {lv.need('load', T, U)}(ra);")
    return lv.fn(lv.name("loadf_m", T, U), lv.vt(T, U),
                 ["const void *p", "int64_t s", "int64_t o", "int64_t b", "int64_t n", f"{lv.mt(U)} m"], b)


def gen_storef(lv, T, U, masked):
    """The lanes of v (of m only) to the field: a scatter by constant offsets
    under AVX-512, element stores from registers for fields of 32 and 64
    bits elsewhere, a store per lane otherwise."""
    L = lv.V // U
    ly = lv.lay(T, U)
    b = Body()
    b("uintptr_t a = (uintptr_t)p + (uintptr_t)b * (uintptr_t)s + (uintptr_t)o;")
    params = ["void *p", "int64_t s", "int64_t o", "int64_t b"] + ([f"{lv.mt(U)} m"] if masked else []) + \
        [f"{lv.vt(T, U)} v"]
    name = lv.name("storef_m" if masked else "storef", T, U)
    if SCATTER and lv.k and native_field(lv, T, U):
        b(f"if ((uint64_t)s <= 0x7fffffffu / {L}u) {{")
        offs = b.tmp("__m512i" if ly.lpr == 16 else "__m256i" if ly.lpr == 8 else "__m128i", offsets(ly.lpr))
        ks = m_to_t(lv, b, U, T, "m") if masked else [None] * ly.n
        for k, (v, km) in enumerate(zip(lv.regs(T, U, "v"), ks)):
            b("    " + field_scatter(lv, T, ly.rb, lane_addr(k * ly.lpr), offs, v, km))
        b("    return;")
        b("}")
    elif BITS[T] in (32, 64) and L <= INLINE_LANES:
        field_lane_stores(lv, b, T, U, masked)
        return lv.fn(name, "void", params, b)
    b(f"{{ {CT[T]} va[{L}];")
    b(f"{lv.need('store', T, U)}(va, v);")
    if L <= INLINE_LANES and not masked:
        b(f"for (int l = 0; l < {L}; l++) memcpy((void *)(a + (uintptr_t)l * (uintptr_t)s), &va[l], sizeof(va[0]));")
    elif L <= INLINE_LANES:
        b(f"uint64_t mb = {lv.need('mbits', U)}(m);")
        b(f"for (int l = 0; l < {L}; l++) if ((mb >> l) & 1) memcpy((void *)(a + (uintptr_t)l * (uintptr_t)s), &va[l], sizeof(va[0]));")
    else:
        b(f"gs_xlanes_stf(a, s, va, {lv.need('mbits', U) + '(m)' if masked else '~0ull'}, {L}, sizeof(va[0]));")
    b("}")
    return lv.fn(name, "void", params, b)


def gen_idx(lv, IT, U):
    """The bounds check of a gather's index i, for the lanes of m: the
    lowest lane outside an array of n fails as the scalar check would."""
    L = lv.V // U
    UT = ut(IT)
    b = Body()
    if isu(IT):
        mx = f"{CT[UT]}"
        b(f"{lv.mt(U)} ok = {lv.need('mor', U)}({lv.need('lt', IT, U)}(i, {lv.need('splat', IT, U)}"
          f"(({mx})((uint64_t)n > (uint64_t)({mx})~({mx})0 ? (uint64_t)({mx})~({mx})0 : (uint64_t)n))), "
          f"{lv.need('msplat', U)}((uint64_t)n > (uint64_t)({mx})~({mx})0));")
    else:
        smax = {8: "0x7fu", 16: "0x7fffu", 32: "0x7fffffffu", 64: "0x7fffffffffffffffull"}[BITS[IT]]
        b(f"{lv.mt(U)} ok = {lv.need('lt', UT, U)}(i, {lv.need('splat', UT, U)}"
          f"(({CT[UT]})((uint64_t)n > (uint64_t){smax} ? (uint64_t){smax} + 1 : (uint64_t)n)));")
    b(f"{lv.mt(U)} bad = {lv.need('mandn', U)}(m, ok);")
    b(f"if ({lv.need('any', U)}(bad)) {{")
    b(f"    {CT[IT]} ia[{L}];")
    b(f"    uint64_t mb = {lv.need('mbits', U)}(bad);")
    b(f"    {lv.need('store', IT, U)}(ia, i);")
    b(f"    for (int l = 0; l < {L}; l++) if ((mb >> l) & 1) gs_idxfail((int64_t)ia[l], n, f, ln);")
    b("}")
    return lv.fn(lv.name("idx", IT, U), "void",
                 [f"{lv.vt(IT, U)} i", "int64_t n", f"{lv.mt(U)} m", "const char *f", "int ln"], b)


def gen_gather(lv, T, IT, U, field):
    """Lane l the element (or its field) at index i[l] for the lanes of m;
    no element is read for the others, whose lanes are zero."""
    L = lv.V // U
    ly = lv.lay(T, U)
    B = BITS[T]
    b = Body()
    if not field and lv.sse41 and B == U and U in (32, 64):
        e = fsuf(T) if isf(T) else f"epi{B}"
        rb = ly.rb
        ix = lv.need("conv", IT, "i32" if U == 32 else "i64", U)
        cond = "(int64_t)n <= 0x7fffffff" if U == 32 else "1"
        b(f"if ({cond}) {{")
        b(f"    {ireg(rb)} ix = {ix}(i);")
        sc = B // 8
        z = Reg(lv, rb, T).zero()
        w = "i32" if U == 32 else "i64"
        if lv.k:
            b(f"    return {pfx(rb)}_mask_{w}gather_{e}({z}, m, ix, p, {sc});")
        else:
            ct = {32: "const int *", 64: "const long long *"}[B] if not isf(T) else f"const {CT[T]} *"
            mk = Reg(lv, rb, T).fromi("m")
            b(f"    return {pfx(rb)}_mask_{w}gather_{e}({z}, ({ct})p, ix, {mk}, {sc});")
        b("}")
    if L <= INLINE_LANES:
        # Every lane reads, the ones that are off element 0, which exists
        # where a lane is on.
        b(f"{{ {CT[T]} ra[{L}];")
        b(f"{CT[IT]} ia[{L}];")
        b(f"if (!{lv.need('any', U)}(m)) return {lv.need('zero', T, U)}();")
        b(f"{lv.need('store', IT, U)}(ia, {lv.need('sel', IT, U)}(m, i, {lv.need('zero', IT, U)}()));")
        # A slice of a packed array field can start at any byte.
        offset = "o + (int64_t)ia[l] * s" if field else "(int64_t)ia[l] * sizeof(ra[0])"
        b(f"for (int l = 0; l < {L}; l++) memcpy(&ra[l], (const char *)p + {offset}, sizeof(ra[0]));")
        b("(void)n;")
        b(f"return {lv.need('load', T, U)}(ra); }}")
        params = ["const void *p", "int64_t n"] + (["int64_t s", "int64_t o"] if field else []) + \
            [f"{lv.vt(IT, U)} i", f"{lv.mt(U)} m"]
        return lv.fn(lv.name("gatherf" if field else "gather", T, IT, U), lv.vt(T, U), params, b)
    b(f"{{ {CT[T]} ra[{L}];")
    b(f"int64_t ia[{L}];")
    b(f"{lv.need('store', 'i64', U)}(ia, {lv.need('conv', IT, 'i64', U)}(i));")
    if field:
        b(f"gs_xgather(ra, (uintptr_t)p + (uintptr_t)o, s, ia, {lv.need('mbits', U)}(m), {L}, sizeof(ra[0]));")
    else:
        b(f"gs_xgather(ra, (uintptr_t)p, sizeof(ra[0]), ia, {lv.need('mbits', U)}(m), {L}, sizeof(ra[0]));")
    b(f"(void)n;")
    b(f"return {lv.need('load', T, U)}(ra); }}")
    params = ["const void *p", "int64_t n"] + (["int64_t s", "int64_t o"] if field else []) + \
        [f"{lv.vt(IT, U)} i", f"{lv.mt(U)} m"]
    return lv.fn(lv.name("gatherf" if field else "gather", T, IT, U), lv.vt(T, U), params, b)


# --- the table ---------------------------------------------------------------

def _ints(T):
    return not isf(T)


def _floats(T):
    return isf(T)


def _any(T):
    return True


# op: (generator, which T, shared between the signed and unsigned type of a width)
OPS = {
    "splat": (gen_splat, _any, True),
    "const": (gen_const, _any, True),
    "zero": (gen_zero, _any, True),
    "iota": (gen_iota, _any, True),
    "lin": (gen_lin, _ints, True),
    "add": (lambda lv, T, U: gen_bin(lv, "add", T, U), _any, True),
    "sub": (lambda lv, T, U: gen_bin(lv, "sub", T, U), _any, True),
    "mul": (lambda lv, T, U: gen_bin(lv, "mul", T, U), _any, True),
    "div": (gen_div, _any, False),
    "neg": (gen_neg, _any, True),
    "and": (lambda lv, T, U: gen_bin(lv, "and", T, U), _ints, True),
    "or": (lambda lv, T, U: gen_bin(lv, "or", T, U), _ints, True),
    "xor": (lambda lv, T, U: gen_bin(lv, "xor", T, U), _ints, True),
    "not": (gen_not, _ints, True),
    "shl": (lambda lv, T, U: gen_shift(lv, "shl", T, U), _ints, True),
    "shr": (lambda lv, T, U: gen_shift(lv, "shr", T, U), _ints, False),
    "divk": (gen_divk, _ints, False),
    "modk": (gen_modk, _ints, False),
    "divl": (lambda lv, T, U: gen_divl(lv, "divl", T, U), _ints, False),
    "modl": (lambda lv, T, U: gen_divl(lv, "modl", T, U), _ints, False),
    "fmod": (gen_fmod, _floats, False),
    "lt": (lambda lv, T, U: gen_cmp(lv, "lt", T, U), _any, False),
    "le": (lambda lv, T, U: gen_cmp(lv, "le", T, U), _any, False),
    "gt": (lambda lv, T, U: gen_cmp(lv, "gt", T, U), _any, False),
    "ge": (lambda lv, T, U: gen_cmp(lv, "ge", T, U), _any, False),
    "eq": (lambda lv, T, U: gen_cmp(lv, "eq", T, U), _any, True),
    "ne": (lambda lv, T, U: gen_cmp(lv, "ne", T, U), _any, True),
    "sel": (gen_sel, _any, True),
    "m2i": (gen_m2i, _ints, True),
    "i2m": (gen_i2m, _any, True),
    "load": (gen_load, _any, True),
    "store": (gen_store, _any, True),
    "load_m": (gen_load_m, _any, True),
    "store_m": (gen_store_m, _any, True),
    "get": (gen_get, _any, False),
    "set": (gen_set, _any, True),
    "sqrt": (lambda lv, T, U: gen_math(lv, "sqrt", T, U), _floats, False),
    "abs": (lambda lv, T, U: gen_math(lv, "abs", T, U), _floats, False),
    "floor": (lambda lv, T, U: gen_math(lv, "floor", T, U), _floats, False),
    "ceil": (lambda lv, T, U: gen_math(lv, "ceil", T, U), _floats, False),
    "trunc": (lambda lv, T, U: gen_math(lv, "trunc", T, U), _floats, False),
    "loadf": (gen_loadf, _any, True),
    "loadf_m": (gen_loadf_m, _any, True),
    "storef": (lambda lv, T, U: gen_storef(lv, T, U, False), _any, True),
    "storef_m": (lambda lv, T, U: gen_storef(lv, T, U, True), _any, True),
}
# Ops of a unit alone, of an element type and an index type and a unit, and
# of two types and a unit.
UOPS = {
    "mfalse": gen_mfalse, "mtrue": gen_mtrue, "msplat": gen_msplat,
    "mand": lambda lv, U: gen_mbin(lv, "mand", U), "mor": lambda lv, U: gen_mbin(lv, "mor", U),
    "mxor": lambda lv, U: gen_mbin(lv, "mxor", U), "mandn": lambda lv, U: gen_mbin(lv, "mandn", U),
    "mnot": gen_mnot, "msel": gen_msel, "any": gen_any, "mbits": gen_mbits, "idxlin_m": gen_idxlin_m,
    "mget": gen_mget, "mset": gen_mset,
}
TOPS = {"conv": gen_conv, "f2i": gen_f2i, "cast": gen_cast,
        "gather": lambda lv, T, IT, U: gen_gather(lv, T, IT, U, False),
        "gatherf": lambda lv, T, IT, U: gen_gather(lv, T, IT, U, True)}
FOPS = {"lin2f": gen_lin2f, "cvtt": gen_cvtt, "q2f": gen_q2f, "idx": gen_idx}


def need(self, op, *args):
    if op in UOPS:
        return UOPS[op](self, *args)
    if op in TOPS:
        return TOPS[op](self, *args)
    if op in FOPS:
        return FOPS[op](self, *args)
    T, U = args
    gen, ok, shared = OPS[op]
    assert ok(T), (op, T)
    if shared and isu(T):
        return self.alias(self.name(op, T, U), need(self, op, it(T), U))
    return gen(self, T, U)


Level.need = need


def domain(op):
    """The (type, ...) combinations of an operation: every one runtime.h's
    vector extensions take."""
    if op in UOPS:
        return [()]
    if op in OPS:
        return [(T,) for T in TYPES if OPS[op][1](T)]
    if op == "conv":
        return [(F, T) for F in TYPES for T in TYPES]
    if op == "f2i":
        return [(F, T) for F in TYPES if isf(F) for T in TYPES if not isf(T)]
    if op == "cast":
        return [(F, T) for F in TYPES for T in TYPES if BITS[F] == BITS[T]]
    if op in ("gather", "gatherf"):
        return [(T, IT) for T in TYPES for IT in INTS]
    if op in ("lin2f", "q2f"):
        return [(F,) for F in TYPES if isf(F)]
    if op == "idx":
        return [(IT,) for IT in INTS]
    if op == "cvtt":
        return []
    raise KeyError(op)


ALLOPS = list(UOPS) + list(OPS) + list(TOPS) + list(FOPS)


def fill_level(lv):
    """Every function of level lv: every operation at every type and unit."""
    for U in UNITS:
        lv.unit = U
        for op in ALLOPS:
            for args in domain(op):
                lv.need(op, *args, U)
    lv.unit = None


def level_text(V):
    lv = Level(V)
    fill_level(lv)
    units = {U: "".join(lv.buckets.get(U, [])) for U in UNITS}
    return lv.typedefs(), "".join(lv.buckets[None]), units


HEADER = r"""/* Lanes (§11.3) in x86 intrinsics: the vocabulary of runtime.h's lane
   layer, generated by scripts/gen_spmd_intrin.py. Do not edit; change the
   script and run it.

   The same operations as the vector-extension implementation in runtime.h,
   with the same results bit for bit and the same aborts: the default under
   MSVC, which has no vector extensions, and under gcc on x86-64, whose code
   for them falls behind clang's; -DGS_SPMD_INTRIN=1 selects it under clang
   and =0 the vector extensions under gcc, so the two can be compared on one
   program. Each operation is a static force-inlined function per element
   type T, lane unit U and register width, gs_x<V>_<op>_<T>_<U>, and the
   gs_v<op> macros pick the one of the width GS_VBITS names: 128 (SSE2, and
   nothing past it), 256 (AVX2) or 512 (AVX-512 F, BW, DQ and VL). A width
   is compiled where it is the translation unit's (GS_VBITS_BASE) and where
   a function's version needs it (GS_SIMD_HAS, runtime.h), its functions
   then built for that version's target.

   Who pays for this file, and what. It is 2.5 MB, 52,000 lines: every
   operation at every element type, lane unit and register width, since C
   under MSVC has neither vector types nor a way to write one definition
   for all of them.

   - A program with no lowered simd for gets none of it. The compiler
     writes the file into a program's C, after runtime.h, only where it
     lowered a loop (CodeGen::spmdlowered), and never for the JIT.
   - A program with one gets the sections of the lane units its loops have
     (LanesFor in main.cpp cuts each #if GS_LANES_U<unit> section it has no
     use for): 0.6 MB for loops of unit 32, the usual case, on top of a C
     file of 0.2 MB.
   - Of that, the C compiler compiles the widths the build has: under
     clang, whose lanes are runtime.h's vector extensions, none (the #if
     below); elsewhere the translation unit's width and the versions'
     (three by default, one with goose --simd <level>). Every function is
     static and either inlined or unreferenced, so the program holds what
     its loops call and nothing else. One width of unit 32 costs cl about
     15 ms to read.
   - What costs is the loop: its body is these functions inlined, once per
     version. A small kernel (Mandelbrot) takes cl 0.46 s by default
     against 0.34 s with the loop left scalar (-DGS_SPMD=0). A large one
     takes far longer: bench/spmd's volume kernel builds in 6.1 s by
     default, 2.5 s with --simd avx512 (one version) and 0.9 s scalar;
     clang takes about 1 s each way.
   - The compiler embeds the file (runtime_inline.h), which is 2.5 of its
     executable's 8.7 MB.

   Having the compiler emit only the operations a program's loops use
   would remove the first three costs and move this generator into it;
   docs/design/child_threads.md, section 8, has that as an open item.

   A vector is the registers its lanes fill, the low part of one 128-bit
   register where they fill less, and a struct of registers where they fill
   several. A mask is a register of the unit's lane width, all ones or zero
   per lane, under SSE2 and AVX2, and a mask register (__mmask<lanes>) under
   AVX-512. Integer division by a divisor that differs between lanes, a
   64-bit one by any divisor but a power of two, a float's remainder and the
   conversions x86 lacks below AVX-512 (64-bit integers to f32) go lane by
   lane, as do a
   shift whose count differs between lanes where the level has no such
   shift, a masked load or store at a run that leaves the array, and a
   float-to-integer cast with a lane outside i32. */
#if GS_SPMD && GS_SPMD_INTRIN
#include <immintrin.h>

/* MSVC takes these intrinsics in any function, whatever /arch says, so a
   function's AVX2 and AVX-512 versions (GS_SIMD, runtime.h) need no target
   attribute there: a version's lowered loops are in its own registers, and
   the rest of its code is the baseline's. A program that has this file has
   a lowered loop, so here is where MSVC's versions are turned on, up to the
   level -DGS_SIMD asked for (GS_SIMD_MSVC, where runtime.h kept it). */
#if defined(_MSC_VER) && !defined(__clang__)
#ifndef GS_SIMD_MSVC
#define GS_SIMD_MSVC 2
#endif
#if GS_SIMD_MSVC >= 1
#undef GS_SIMD
#define GS_SIMD GS_SIMD_MSVC
#define GS_SIMD_TARGET1
#define GS_SIMD_TARGET2
/* The CPU's level capped at GS_SIMD, detected at the first call and kept;
   every thread computes the same. */
static __inline int gs_simd_level(void) {
    static volatile int level = -1;
    int l = level;
    if (l < 0) {
        l = gs_simd_detect();
        if (l > GS_SIMD) l = GS_SIMD;
        level = l;
    }
    return l;
}
#endif
#endif

#if GS_SIMD_BASE >= 2
#define GS_VBITS_BASE 512
#elif GS_SIMD_BASE >= 1
#define GS_VBITS_BASE 256
#else
#define GS_VBITS_BASE 128
#endif
#define GS_VBITS GS_VBITS_BASE
#define GS_VW_128_8 16
#define GS_VW_128_16 8
#define GS_VW_128_32 4
#define GS_VW_128_64 2
#define GS_VW_256_8 32
#define GS_VW_256_16 16
#define GS_VW_256_32 8
#define GS_VW_256_64 4
#define GS_VW_512_8 64
#define GS_VW_512_16 32
#define GS_VW_512_32 16
#define GS_VW_512_64 8
#define GS_VW(U) GS_CAT(GS_CAT(GS_VW_, GS_VBITS), _##U)

/* The function of an operation at GS_VBITS: gs_x<V>_<name>. */
#define GS_XF(name) GS_XF_(GS_VBITS, name)
#define GS_XF_(V, name) GS_XF__(V, name)
#define GS_XF__(V, name) gs_x##V##_##name

/* The vector code is inlined into the loop; what goes lane by lane is not,
   which keeps a loop of 32 or 64 lanes from holding that many copies of each
   (MSVC took minutes over one such function).

   C compiler bug workaround [msvc-vzeroupper-return]
   (test/cc_bugs/README.md): such a function hands a vector of 256 or 512
   bits back through its first parameter, as gs_x<V>_<op>_o, with an inlined
   gs_x<V>_<op> around it that returns the vector. Returned by value from a
   function that is not inlined, MSVC 19.44 and 19.51 clear all of it but
   the low 128 bits where the unit is built without /arch:AVX2, as a
   function's versions are. */
#if defined(_MSC_VER) && !defined(__clang__)
#define GS_XINL static __forceinline
#define GS_XSLOW static __declspec(noinline)
#define GS_XHELP static __declspec(noinline)
#else
#define GS_XINL static inline __attribute__((always_inline, unused))
#define GS_XSLOW static __attribute__((noinline, unused))
#define GS_XHELP static __attribute__((noinline, unused))
#endif
/* C compiler bug workaround [msvc-add-zero] (test/cc_bugs/README.md).
   A float in every lane where it may be a +0.0 the C compiler knows: a
   splat of anything but a literal that is not zero (gs_vconst), and a zero.
   MSVC, from 19.14 through the 19.52 preview, folds a vector add of a
   constant +0.0 to its other operand, which is wrong where that is -0.0. An
   integer broadcast of the scalar it does not take for a constant, and the
   add is computed; a variable costs the one broadcast set1 costs. Under
   MSVC these must not become set1 or setzero again. */
#if defined(_MSC_VER) && !defined(__clang__)
#define GS_XFSPLAT_PS128(x) _mm_castsi128_ps(_mm_shuffle_epi32(_mm_castps_si128(_mm_set_ss(x)), 0))
#define GS_XFSPLAT_PD128(x) _mm_castsi128_pd(_mm_shuffle_epi32(_mm_castpd_si128(_mm_set_sd(x)), 0x44))
#define GS_XFSPLAT_PS256(x) _mm256_castsi256_ps(_mm256_broadcastd_epi32(_mm_castps_si128(_mm_set_ss(x))))
#define GS_XFSPLAT_PD256(x) _mm256_castsi256_pd(_mm256_broadcastq_epi64(_mm_castpd_si128(_mm_set_sd(x))))
#define GS_XFSPLAT_PS512(x) _mm512_castsi512_ps(_mm512_broadcastd_epi32(_mm_castps_si128(_mm_set_ss(x))))
#define GS_XFSPLAT_PD512(x) _mm512_castsi512_pd(_mm512_broadcastq_epi64(_mm_castpd_si128(_mm_set_sd(x))))
#else
#define GS_XFSPLAT_PS128(x) _mm_set1_ps(x)
#define GS_XFSPLAT_PD128(x) _mm_set1_pd(x)
#define GS_XFSPLAT_PS256(x) _mm256_set1_ps(x)
#define GS_XFSPLAT_PD256(x) _mm256_set1_pd(x)
#define GS_XFSPLAT_PS512(x) _mm512_set1_ps(x)
#define GS_XFSPLAT_PD512(x) _mm512_set1_pd(x)
#endif
/* A width above the translation unit's is built for a function's version
   at that level (GS_SIMD_HAS, runtime.h), under the version's target (clang
   and gcc; MSVC takes these intrinsics in any function). */
#define GS_X128_F GS_XINL
#define GS_X128_SLOW GS_XSLOW
#if GS_SIMD_HAS(1)
#define GS_X256_F GS_XINL GS_SIMD_TARGET1
#define GS_X256_SLOW GS_XSLOW GS_SIMD_TARGET1
#else
#define GS_X256_F GS_XINL
#define GS_X256_SLOW GS_XSLOW
#endif
#if GS_SIMD_HAS(2)
#define GS_X512_F GS_XINL GS_SIMD_TARGET2
#define GS_X512_SLOW GS_XSLOW GS_SIMD_TARGET2
#else
#define GS_X512_F GS_XINL
#define GS_X512_SLOW GS_XSLOW
#endif

/* The units a program's lowered loops have, each a section below: the
   compiler defines GS_LANES_UNITS and a GS_LANES_U<unit> for each of them;
   without those, every unit's. */
#ifndef GS_LANES_UNITS
#define GS_LANES_U8 1
#define GS_LANES_U16 1
#define GS_LANES_U32 1
#define GS_LANES_U64 1
#endif

#define GS_V(T, U) GS_XF(v_##T##_##U)
#define GS_VM(U) GS_XF(m_##U)
"""

DISPATCH = r"""
/* The vocabulary (runtime.h's lane layer has each one's meaning). */
#define gs_vsplat(T, U, x) GS_XF(splat_##T##_##U)(x)
#define gs_vconst(T, U, k) GS_XF(const_##T##_##U)(k)
#define gs_viota(T, U) GS_XF(iota_##T##_##U)()
#define gs_vzero(T, U) GS_XF(zero_##T##_##U)()
#define gs_vlin(T, U, b, s) GS_XF(lin_##T##_##U)((uint64_t)(b), (uint64_t)(s))
#define gs_vlin2f(F, U, b, s) GS_XF(lin2f_##F##_##U)((int64_t)(b), (int64_t)(s))
#define gs_vmfalse(U) GS_XF(mfalse_##U)()
#define gs_vmtrue(U) GS_XF(mtrue_##U)()
#define gs_vmsplat(U, c) GS_XF(msplat_##U)((c) != 0)
#define gs_vmand(U, a, b) GS_XF(mand_##U)(a, b)
#define gs_vmor(U, a, b) GS_XF(mor_##U)(a, b)
#define gs_vmxor(U, a, b) GS_XF(mxor_##U)(a, b)
#define gs_vmnot(U, a) GS_XF(mnot_##U)(a)
#define gs_vmandn(U, a, b) GS_XF(mandn_##U)(a, b)
#define gs_vmsel(U, m, a, b) GS_XF(msel_##U)(m, a, b)
#define gs_vany(U, m) GS_XF(any_##U)(m)
#define gs_vadd(T, U, a, b) GS_XF(add_##T##_##U)(a, b)
#define gs_vsub(T, U, a, b) GS_XF(sub_##T##_##U)(a, b)
#define gs_vmul(T, U, a, b) GS_XF(mul_##T##_##U)(a, b)
#define gs_vdiv(T, U, a, b) GS_XF(div_##T##_##U)(a, b)
#define gs_vneg(T, U, a) GS_XF(neg_##T##_##U)(a)
#define gs_vand(T, U, a, b) GS_XF(and_##T##_##U)(a, b)
#define gs_vor(T, U, a, b) GS_XF(or_##T##_##U)(a, b)
#define gs_vxor(T, U, a, b) GS_XF(xor_##T##_##U)(a, b)
#define gs_vnot(T, U, a) GS_XF(not_##T##_##U)(a)
#define gs_vshl(T, U, a, n) GS_XF(shl_##T##_##U)(a, n)
#define gs_vshr(T, U, a, n) GS_XF(shr_##T##_##U)(a, n)
#define gs_vdivk(T, U, a, d) GS_XF(divk_##T##_##U)(a, d)
#define gs_vmodk(T, U, a, d) GS_XF(modk_##T##_##U)(a, d)
#define gs_vdivl(T, U, a, b, m, f, l) GS_XF(divl_##T##_##U)(a, b, m, f, l)
#define gs_vmodl(T, U, a, b, m, f, l) GS_XF(modl_##T##_##U)(a, b, m, f, l)
#define gs_vfmod(T, U, a, b) GS_XF(fmod_##T##_##U)(a, b)
#define gs_vlt(T, U, a, b) GS_XF(lt_##T##_##U)(a, b)
#define gs_vle(T, U, a, b) GS_XF(le_##T##_##U)(a, b)
#define gs_vgt(T, U, a, b) GS_XF(gt_##T##_##U)(a, b)
#define gs_vge(T, U, a, b) GS_XF(ge_##T##_##U)(a, b)
#define gs_veq(T, U, a, b) GS_XF(eq_##T##_##U)(a, b)
#define gs_vne(T, U, a, b) GS_XF(ne_##T##_##U)(a, b)
#define gs_vsel(T, U, m, a, b) GS_XF(sel_##T##_##U)(m, a, b)
#define gs_vconv(F, T, U, x) GS_XF(conv_##F##_##T##_##U)(x)
#define gs_vm2i(T, U, m) GS_XF(m2i_##T##_##U)(m)
#define gs_vi2m(T, U, x) GS_XF(i2m_##T##_##U)(x)
#define gs_vf2i(F, T, U, x) GS_XF(f2i_##F##_##T##_##U)(x)
#define gs_vload(T, U, p) GS_XF(load_##T##_##U)(p)
#define gs_vstore(T, U, p, v) GS_XF(store_##T##_##U)(p, v)
#define gs_vload_m(T, U, p, b, n, m) GS_XF(load_m_##T##_##U)(p, b, n, m)
#define gs_vstore_m(T, U, p, b, n, m, v) GS_XF(store_m_##T##_##U)(p, b, n, m, v)
#define gs_vidxlin_m(U, b, n, m, f, l) GS_XF(idxlin_m_##U)(b, n, m, f, l)
#define gs_vq2f(T, U, x) GS_XF(q2f_##T##_##U)(x)
#define gs_vget(T, U, v, l) GS_XF(get_##T##_##U)(v, l)
#define gs_vset(T, U, v, l, x) ((void)((v) = GS_XF(set_##T##_##U)(v, l, x)))
#define gs_vmget(U, m, l) GS_XF(mget_##U)(m, l)
#define gs_vmset(U, m, l, c) ((void)((m) = GS_XF(mset_##U)(m, l, (c) != 0)))
#define gs_vsqrt(T, U, a) GS_XF(sqrt_##T##_##U)(a)
#define gs_vabs(T, U, a) GS_XF(abs_##T##_##U)(a)
#define gs_vfloor(T, U, a) GS_XF(floor_##T##_##U)(a)
#define gs_vceil(T, U, a) GS_XF(ceil_##T##_##U)(a)
#define gs_vtrunc(T, U, a) GS_XF(trunc_##T##_##U)(a)
#define gs_vcast(F, T, U, x) GS_XF(cast_##F##_##T##_##U)(x)
#define gs_vloadf(T, U, p, s, o, b) GS_XF(loadf_##T##_##U)(p, s, o, b)
#define gs_vloadf_m(T, U, p, s, o, b, n, m) GS_XF(loadf_m_##T##_##U)(p, s, o, b, n, m)
#define gs_vstoref(T, U, p, s, o, b, v) GS_XF(storef_##T##_##U)(p, s, o, b, v)
#define gs_vstoref_m(T, U, p, s, o, b, m, v) GS_XF(storef_m_##T##_##U)(p, s, o, b, m, v)
#define gs_vidx(IT, U, i, n, m, f, l) GS_XF(idx_##IT##_##U)(i, n, m, f, l)
#define gs_vgather(T, U, p, n, IT, i, m) GS_XF(gather_##T##_##IT##_##U)(p, n, i, m)
#define gs_vgatherf(T, U, p, n, s, o, IT, i, m) GS_XF(gatherf_##T##_##IT##_##U)(p, n, s, o, i, m)

/* Lane by lane, for the lanes whose bit is set in mb, of w elements of
   `size` bytes: element b + l of p into r[l], zero in the others; v[l] to
   element b + l of p; and the bounds check of b + l in an array of n, the
   lowest lane's failure first. */
GS_XHELP void gs_xlanes_ld(void *r, const void *p, int64_t b, uint64_t mb, int w, int size) {
    memset(r, 0, (size_t)w * (size_t)size);
    for (int l = 0; l < w; l++)
        if ((mb >> l) & 1) memcpy((char *)r + l * size, (const char *)p + (b + l) * size, (size_t)size);
}
GS_XHELP void gs_xlanes_st(void *p, int64_t b, const void *v, uint64_t mb, int w, int size) {
    for (int l = 0; l < w; l++)
        if ((mb >> l) & 1) memcpy((char *)p + (b + l) * size, (const char *)v + l * size, (size_t)size);
}
/* One element of 32 or 64 bits at an address, as a scalar of its type,
   whatever the address's alignment. */
GS_XINL int32_t gs_xld32(uintptr_t a) { int32_t x; memcpy(&x, (const void *)a, 4); return x; }
GS_XINL long long gs_xld64(uintptr_t a) { long long x; memcpy(&x, (const void *)a, 8); return x; }
GS_XINL float gs_xld32f(uintptr_t a) { float x; memcpy(&x, (const void *)a, 4); return x; }
GS_XINL double gs_xld64f(uintptr_t a) { double x; memcpy(&x, (const void *)a, 8); return x; }
GS_XINL void gs_xst32(uintptr_t a, int32_t x) { memcpy((void *)a, &x, 4); }

/* The same for fields at a stride of s bytes from address a: lane l's at
   a + l * s; and a gather, lane l's at a + ix[l] * s. */
GS_XHELP void gs_xlanes_ldf(void *r, uintptr_t a, int64_t s, uint64_t mb, int w, int size) {
    memset(r, 0, (size_t)w * (size_t)size);
    for (int l = 0; l < w; l++)
        if ((mb >> l) & 1) memcpy((char *)r + l * size, (const void *)(a + (uintptr_t)l * (uintptr_t)s), (size_t)size);
}
GS_XHELP void gs_xlanes_stf(uintptr_t a, int64_t s, const void *v, uint64_t mb, int w, int size) {
    for (int l = 0; l < w; l++)
        if ((mb >> l) & 1) memcpy((void *)(a + (uintptr_t)l * (uintptr_t)s), (const char *)v + l * size, (size_t)size);
}
GS_XHELP void gs_xgather(void *r, uintptr_t a, int64_t s, const int64_t *ix, uint64_t mb, int w, int size) {
    memset(r, 0, (size_t)w * (size_t)size);
    for (int l = 0; l < w; l++)
        if ((mb >> l) & 1)
            memcpy((char *)r + l * size, (const void *)(a + (uintptr_t)ix[l] * (uintptr_t)s), (size_t)size);
}
GS_XHELP void gs_xidx_m(int64_t b, int64_t n, uint64_t mb, int w, const char *f, int ln) {
    for (int l = 0; l < w; l++)
        if (((mb >> l) & 1) && (uint64_t)b + (uint64_t)l >= (uint64_t)n)
            gs_idxfail((int64_t)((uint64_t)b + (uint64_t)l), n, f, ln);
}

/* The bounds check of the elements b .. b + GS_VW(U) - 1 of an array of n,
   every lane on: the scalar check's failure for the lowest lane outside. */
GS_XHELP GS_NORETURN void gs_vidxfail(int64_t b, int64_t w, int64_t n,
                                                const char *file, int line) {
    for (int64_t l = 0; l < w; l++)
        if ((uint64_t)b + (uint64_t)l >= (uint64_t)n)
            gs_idxfail((int64_t)((uint64_t)b + (uint64_t)l), n, file, line);
    gs_idxfail(b, n, file, line);
}
#define gs_vidxlin(U, b, n, f, l) \
    ((uint64_t)(b) < (uint64_t)(n) && (uint64_t)((n) - (b)) >= (uint64_t)GS_VW(U) \
         ? (void)0 : gs_vidxfail((b), GS_VW(U), (n), (f), (l)))
"""

LEVEL_COND = {
    128: "GS_VBITS_BASE == 128",
    256: "GS_VBITS_BASE == 256 || GS_SIMD_HAS(1)",
    512: "GS_VBITS_BASE == 512 || GS_SIMD_HAS(2)",
}


def generate():
    parts = [HEADER, DISPATCH]
    for V in LEVELS:
        types, common, units = level_text(V)
        parts.append(f"\n/* ---- {V} bits ---- */\n#if {LEVEL_COND[V]}\n")
        parts.append(types)
        parts.append(common)
        for U in UNITS:
            parts.append(f"#if GS_LANES_U{U}\n{units[U]}#endif /* GS_LANES_U{U} */\n")
        parts.append("#endif\n")
    parts.append("\n#endif\n")
    return "".join(parts)


MACRO_ONLY = {"idxlin"}   # gs_vidxlin: a macro here as there


def vocab_problems(text=None):
    """What the header lacks of the vocabulary: every gs_v<op> the vector
    extensions define in runtime.h, at every type and unit combination its
    operation takes (domain) and at every level, must be a dispatch macro and
    a function (or alias) of the header."""
    import re
    rt = (ROOT / "src" / "runtime" / "runtime.h").read_text(encoding="utf-8")
    names = sorted(set(re.findall(r"#define gs_v([a-z0-9_]+)\(", rt)))
    text = text if text is not None else OUT.read_text(encoding="utf-8")
    have = set(re.findall(r"^(?:GS_X\d+_(?:F|SLOW) [^\n(]*? |#define )(gs_x\d+_[a-z0-9_]+)", text, re.M))
    problems = []
    for n in names:
        if f"#define gs_v{n}(" not in text:
            problems.append(f"gs_v{n}: no dispatch macro")
        if n in MACRO_ONLY:
            continue
        op = n
        if op not in UOPS and op not in OPS and op not in TOPS and op not in FOPS:
            problems.append(f"gs_v{n}: an operation the generator has no entry for")
            continue
        for V in LEVELS:
            for U in UNITS:
                for args in domain(op):
                    fn = f"gs_x{V}_" + "_".join([op] + list(args) + [str(U)])
                    if fn not in have:
                        problems.append(f"{fn}: missing")
    return names, problems


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--check", action="store_true", help="fail if the header is not what this writes")
    ap.add_argument("--out", default=str(OUT))
    ap.add_argument("--vocab", action="store_true",
                    help="fail if the header lacks a gs_v operation of runtime.h at any type, unit or level")
    ap.add_argument("--stats", action="store_true",
                    help="print each level's function count and its lane-by-lane functions")
    args = ap.parse_args()
    if args.vocab:
        names, problems = vocab_problems()
        for pr in problems[:50]:
            print(pr)
        if problems:
            sys.exit(f"{len(problems)} missing of the vocabulary's {len(names)} operations")
        print(f"all {len(names)} operations of runtime.h's lane layer at every type, unit and level")
        return
    if args.stats:
        for V in LEVELS:
            lv = Level(V)
            fill_level(lv)
            slows = {}
            for f in lv.out:
                if f.startswith(f"GS_X{V}_SLOW"):
                    name = f.split("(")[0].split()[-1][len(lv.p):]
                    op, rest = name.split("_", 1)
                    slows.setdefault(op, []).append(rest)
            fns = sum(1 for f in lv.out if not f.startswith("#define"))
            print(f"{V}: {fns} functions, {len(lv.out) - fns} aliases, "
                  f"{sum(f.count(chr(10)) for f in lv.out)} lines; lane by lane:")
            for op, combos in sorted(slows.items()):
                print(f"  {op}: {' '.join(combos)}")
        return
    text = generate()
    out = Path(args.out)
    if args.check:
        old = out.read_text(encoding="utf-8") if out.exists() else ""
        if old != text:
            sys.exit(f"{out} is stale: run scripts/gen_spmd_intrin.py")
        return
    out.write_text(text, encoding="utf-8", newline="\n")
    print(f"wrote {out} ({text.count(chr(10))} lines)")


if __name__ == "__main__":
    main()
