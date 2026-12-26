#!/usr/bin/env python3
"""spmd_layer.py: the lane layer's two implementations against each other,
operation by operation. Every operation and (T, U) combination that
scripts/gen_spmd_intrin.py writes in x86 intrinsics (runtime_lanes.h) runs
on inputs full of edge values (type minima and maxima, NaN, infinities,
-0.0, denormals, floats past i32 and i64), and each result is hashed. The
reference is the same program over runtime.h's vector extensions, built by
clang at the same level: lane counts differ between levels, so each level is
compared with its own reference.

    python test/spmd_layer.py [--exe build/Release/goose.exe] [--levels 128,256,512]
                              [--cc clang,v145] [--keep DIR]

The intrinsics are built by clang with -DGS_SPMD_INTRIN=1 and, with v145 in
--cc, by MSVC (whose default they are). A NaN's sign and payload are not
compared: a NaN lane hashes as one value. Aborting operations (bounds checks,
division by zero) are not run; the suite's fixtures and spmd_fuzz.py hold
those. The fuzzer drives the operations through the lowering; this drives
each one directly, at the units and types a random body rarely reaches.
"""
import argparse
import random
import re
import shutil
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import toolchain as tc  # noqa: E402
import gen_spmd_intrin as g  # noqa: E402

N = 512   # elements per input array
FLAGS = {
    "clang": {128: [], 256: ["-mavx2", "-mfma"],
              512: ["-mavx512f", "-mavx512bw", "-mavx512dq", "-mavx512vl", "-mfma"]},
    "v145": {128: [], 256: ["/arch:AVX2"], 512: ["/arch:AVX512"]},
}
PROBE = """
fn k(out: distinct i32[:]) { simd for i in out.len { out[i] = (i as! i32) * 2; } }
fn main() { var o: i32[>..] = []; o.resize(8, 0); k(o); print(o[3]); }
"""

STUBS = r"""
void gs_idxfail(int64_t i, int64_t n, const char *file, int line) {
    (void)file; (void)line;
    printf("idxfail %lld %lld\n", (long long)i, (long long)n);
    exit(3);
}
void gs_divfail(const char *file, int line) { (void)file; (void)line; printf("divfail\n"); exit(3); }
void gs_divovf(const char *file, int line) { (void)file; (void)line; printf("divovf\n"); exit(3); }

#if defined(_MSC_VER) && !defined(__clang__)
static __declspec(noinline) double gs_t_call(double x) { return x < 0 ? -x : x * 0.5; }
#else
static __attribute__((noinline)) double gs_t_call(double x) { return x < 0 ? -x : x * 0.5; }
#endif
/* runtime_ext.h's square roots, which a vector-extension build without a
   vector sqrt calls lane by lane (gcc). */
static double gs_sqrt(double x) { return sqrt(x); }
static float gs_sqrtf(float x) { return sqrtf(x); }
static uint64_t gs_t_hash;
static void gs_t_put(const void *p, int w, int size, int isfloat) {
    const unsigned char *b = (const unsigned char *)p;
    for (int l = 0; l < w; l++) {
        unsigned char e[8];
        memcpy(e, b + l * size, (size_t)size);
        if (isfloat && size == 4) {
            float f;
            memcpy(&f, e, 4);
            if (f != f) memcpy(e, "\x00\x00\xc0\x7f", 4);
        } else if (isfloat) {
            double d;
            memcpy(&d, e, 8);
            if (d != d) memcpy(e, "\x00\x00\x00\x00\x00\x00\xf8\x7f", 8);
        }
        for (int k = 0; k < size; k++) gs_t_hash = (gs_t_hash ^ e[k]) * 1099511628211ull;
    }
}
static void gs_t_begin(void) { gs_t_hash = 14695981039346656037ull; }
static void gs_t_end(const char *name) { printf("%s %016llx\n", name, (unsigned long long)gs_t_hash); }
"""


# Float operands of the vis_* tests, each in every lane in turn.
EDGES = [-0.0, 0.0, 1.0, -1.0, float("inf"), float("-inf"), float("nan"), 2.5, -0.0, 1e-30]


def values(T, rng):
    B = g.BITS[T]
    if g.isf(T):
        big = 3.0e38 if B == 32 else 1.0e300
        edge = [0.0, -0.0, 1.0, -1.0, 0.5, -0.5, 2147483647.0, -2147483648.0, 2147483648.0,
                -2147483649.0, 9.3e18, -9.3e18, 1.8e19, float("inf"), float("-inf"), float("nan"),
                1e-40 if B == 32 else 1e-310, big, -big, 4294967296.5, 123456789.75]
        out = []
        for i in range(N):
            if i < 160:   # a stretch inside i32, so whole vectors take f2i's hardware path
                out.append(rng.choice([rng.uniform(-1e6, 1e6), float(rng.randint(-100, 100)),
                                       rng.uniform(-2.1e9, 2.1e9)]))
            elif rng.random() < 0.3:
                out.append(rng.choice(edge))
            else:
                out.append(rng.choice([rng.uniform(-1e3, 1e3), rng.uniform(-1e12, 1e12),
                                       rng.uniform(-1e20, 1e20)]))
        if B == 32:
            out = [struct.unpack("<f", struct.pack("<f", x))[0] if abs(x) < 3.4e38 or x != x or
                   abs(x) == float("inf") else x for x in out]
        return out
    lo, hi = (-(1 << (B - 1)), (1 << (B - 1)) - 1) if T[0] == "i" else (0, (1 << B) - 1)
    edge = [lo, hi, 0, 1, -1 if lo < 0 else hi - 1, lo + 1, hi // 2, 2, 3, 7, B - 1, B, B + 1]
    out = []
    for _ in range(N):
        r = rng.random()
        if r < 0.25:
            out.append(rng.choice(edge))
        elif r < 0.6:
            out.append(rng.randint(max(lo, -40), min(hi, 40)))
        else:
            out.append(rng.randint(lo, hi))
    return out


def clit(T, v):
    if g.isf(T):
        if v != v:
            return "NAN"
        if v == float("inf"):
            return "INFINITY"
        if v == float("-inf"):
            return "(-INFINITY)"
        s = repr(float(v))
        if s == "-0.0":
            return "-0.0f" if g.BITS[T] == 32 else "-0.0"
        return s + ("f" if g.BITS[T] == 32 else "")
    B = g.BITS[T]
    if T[0] == "u":
        return f"{v}u" + ("ll" if B == 64 else "")
    if B == 64:
        return f"({v + 1}ll - 1)" if v == -(1 << 63) else f"{v}ll"
    return f"({v + 1} - 1)" if v == -(1 << 31) else str(v)


class Prog:
    def __init__(self, V):
        self.V = V
        self.lines = []
        self.tests = []
        self.k = 0

    def test(self, name, body):
        self.k += 1
        fn = f"t{self.k}"
        self.tests.append((fn, name))
        self.lines.append(f"static void {fn}(void) {{\n    gs_t_begin();\n    for (int o = 0; o < 4; o++) {{\n"
                          + "".join(f"        {l}\n" for l in body) + f"    }}\n    gs_t_end(\"{name}\");\n}}\n")


def put(T, U, x):
    return [f"{{ {g.CT[T]} r_[64]; gs_vstore({T}, {U}, r_, {x}); gs_t_put(r_, W, sizeof(r_[0]), {int(g.isf(T))}); }}"]


def putm(U, m):
    return put("u8", U, f"gs_vm2i(u8, {U}, {m})")


def ld(T, U, name, off):
    return f"GS_V({T}, {U}) {name} = gs_vload({T}, {U}, in_{T} + {off});"


def build_tests(V, U):
    """The tests of level V and unit U: every operation the generator writes
    there (its domain), each with its inputs."""
    lv = g.Level(V)
    g.fill_level(lv)
    have = set(lv.done)
    P = Prog(V)

    def has(op, *a):
        return lv.name(op, *a) in have

    offs = "(o * 37 + {k}) % 200"
    mi = f"i{U}"
    W = f"GS_VW({U})"
    pre = [f"const int W = {W};", "(void)W;"]

    def mask_from(name, expr):
        # A mask whose lane l is expr (a C condition over l and o).
        return [f"{g.CT[mi]} {name}k[64];", f"for (int l = 0; l < W; l++) {name}k[l] = ({g.CT[mi]})({expr});",
                f"GS_VM({U}) {name} = gs_vi2m({mi}, {U}, gs_vload({mi}, {U}, {name}k));"]

    for T in g.TYPES:
        ct = g.CT[T]
        fl = int(g.isf(T))
        a, b, c = (ld(T, U, n, offs.format(k=k)) for n, k in (("a", 0), ("b", 101), ("c", 53)))
        P.test(f"load_{T}_{U}", pre + [a] + put(T, U, "a"))
        for op in ("add", "sub", "mul", "and", "or", "xor", "shl", "shr", "fmod"):
            if (T,) in g.domain(op):
                P.test(f"{op}_{T}_{U}", pre + [a, b] + put(T, U, f"gs_v{op}({T}, {U}, a, b)"))
        if g.isf(T):
            P.test(f"div_{T}_{U}", pre + [a, b] + put(T, U, f"gs_vdiv({T}, {U}, a, b)"))
        else:
            # An integer's quotient, by divisors neither 0 nor -1.
            P.test(f"div_{T}_{U}", pre + [a, b, f"GS_V({T}, {U}) one = gs_vsplat({T}, {U}, 1);",
                                         f"b = gs_vsel({T}, {U}, gs_veq({T}, {U}, b, gs_vzero({T}, {U})), one, b);",
                                         f"b = gs_vsel({T}, {U}, gs_veq({T}, {U}, b, gs_vsplat({T}, {U}, ({ct})-1)), one, b);"]
                   + put(T, U, f"gs_vdiv({T}, {U}, a, b)"))
        for op in ("neg", "not", "sqrt", "abs", "floor", "ceil", "trunc"):
            if (T,) in g.domain(op):
                P.test(f"{op}_{T}_{U}", pre + [a] + put(T, U, f"gs_v{op}({T}, {U}, a)"))
        if g.isf(T):
            # Operands the C compiler sees: constants of both zeros, ones,
            # infinities and NaN, from splat, zero and an integer conversion,
            # and the same vector twice. Folding an identity IEEE does not
            # have shows here (MSVC's 0.0 + x is x, [msvc-add-zero] of test/cc_bugs).
            ks = ["0.0", "-0.0", "1.0", "-1.0", "INFINITY", "(-INFINITY)", "NAN", "2.5"]
            sfx = "f" if g.BITS[T] == 32 else ""
            lits = [f"({ct})({k}{sfx if k[0].isdigit() or k[1:2].isdigit() else ''})" for k in ks]
            consts = [f"gs_vsplat({T}, {U}, {k})" for k in lits] + [f"gs_vzero({T}, {U})"]
            # gs_vconst holds the ones that are not zero.
            consts += [f"gs_vconst({T}, {U}, {k})" for k in lits[2:]]
            if ("i32", T) in g.domain("conv"):
                consts.append(f"gs_vconv(i32, {T}, {U}, gs_vzero(i32, {U}))")
            # e: the edge values themselves, -0.0 among them, in every lane
            # in turn.
            e = [f"{ct} ek[64];", "for (int l = 0; l < W; l++) ek[l] = ed_" + T + "[(l + o) % ED];",
                 f"GS_V({T}, {U}) e = gs_vload({T}, {U}, ek);"]
            for op in ("add", "sub", "mul", "div"):
                lines = pre + [a] + e
                for v in ("a", "e"):
                    for k in consts:
                        lines += put(T, U, f"gs_v{op}({T}, {U}, {k}, {v})") + put(T, U, f"gs_v{op}({T}, {U}, {v}, {k})")
                    lines += put(T, U, f"gs_v{op}({T}, {U}, {v}, {v})")
                P.test(f"vis_{op}_{T}_{U}", lines)
            lines = pre + [a] + e
            for v in ("a", "e"):
                for cmp in ("lt", "le", "gt", "ge", "eq", "ne"):
                    lines += putm(U, f"gs_v{cmp}({T}, {U}, {v}, {v})")
                    for k in consts[:2] + consts[6:7]:
                        lines += putm(U, f"gs_v{cmp}({T}, {U}, {v}, {k})")
                lines += put(T, U, f"gs_vsel({T}, {U}, gs_vmtrue({U}), gs_vadd({T}, {U}, {v}, {consts[0]}), {v})")
            for un in ("neg", "sqrt", "abs", "floor", "ceil", "trunc"):
                if (T,) in g.domain(un):
                    for k in consts:
                        lines += put(T, U, f"gs_v{un}({T}, {U}, {k})")
            P.test(f"vis_cmp_{T}_{U}", lines)
        P.test(f"splat_{T}_{U}", pre + [f"{ct} x = in_{T}[o * 11];"] + put(T, U, f"gs_vsplat({T}, {U}, x)"))
        P.test(f"zero_{T}_{U}", pre + put(T, U, f"gs_vzero({T}, {U})"))
        P.test(f"const_{T}_{U}", pre + put(T, U, f"gs_vconst({T}, {U}, ({ct})3)") +
               (put(T, U, f"gs_vconst({T}, {U}, ({ct})-2.5)") if g.isf(T) else []))
        if (T,) in g.domain("lin"):
            P.test(f"lin_{T}_{U}", pre + ["int64_t lb = in_i64[o * 13 + 5];"] +
                   put(T, U, f"gs_vlin({T}, {U}, lb, 1)") + put(T, U, f"gs_vlin({T}, {U}, lb, 3)") +
                   put(T, U, f"gs_vlin({T}, {U}, lb, -2)"))
        for op in ("lt", "le", "gt", "ge", "eq", "ne"):
            P.test(f"{op}_{T}_{U}", pre + [a, b, c] +
                   putm(U, f"gs_v{op}({T}, {U}, a, b)") + putm(U, f"gs_v{op}({T}, {U}, a, a)") +
                   putm(U, f"gs_v{op}({T}, {U}, c, b)"))
        P.test(f"sel_{T}_{U}", pre + [a, b] + mask_from("m", "((l * 7 + o) % 3) == 0") +
               put(T, U, f"gs_vsel({T}, {U}, m, a, b)"))
        if (T,) in g.domain("m2i"):
            P.test(f"m2i_{T}_{U}", pre + mask_from("m", "((l * 5 + o) % 3) != 0") + put(T, U, f"gs_vm2i({T}, {U}, m)"))
        P.test(f"i2m_{T}_{U}", pre + [a, f"GS_VM({U}) m = gs_vi2m({T}, {U}, a);"] + putm(U, "m"))
        if (T,) in g.domain("divk"):
            ds = [7, -3, 1, 2, 100, -128, 64, -16] if T[0] == "i" else [7, 3, 1, 2, 100, 255, 64, 128]
            lines = pre + [a]
            for dv in ds:
                lines += [f"{{ {ct} dv = ({ct})({dv});"] + put(T, U, f"gs_vdivk({T}, {U}, a, dv)") + \
                    put(T, U, f"gs_vmodk({T}, {U}, a, dv)") + ["}"]
            P.test(f"divk_{T}_{U}", lines)
        if (T,) in g.domain("divl"):
            ok = [a, b, f"GS_VM({U}) m = gs_vne({T}, {U}, b, gs_vzero({T}, {U}));"]
            if T == "i64":
                ok += [f"GS_V({T}, {U}) m1 = gs_vsplat({T}, {U}, -1);",
                       f"m = gs_vmand({U}, m, gs_vne({T}, {U}, b, m1));"]
            P.test(f"divl_{T}_{U}", pre + ok + put(T, U, f"gs_vdivl({T}, {U}, a, b, m, \"f\", 1)") +
                   put(T, U, f"gs_vmodl({T}, {U}, a, b, m, \"f\", 1)"))
        # Masked loads and stores: a run inside the array, then one past its
        # end with the lanes past it off.
        lines = pre + mask_from("mm", "((l * 5 + o) % 3) != 0") + mask_from("mp", "l < 3 && ((l + o) & 1)") + \
            [f"{ct} buf[200];", f"{ct} *bp = buf;", f"{ct} *ip = in_{T};",
             "for (int l = 0; l < 200; l++) buf[l] = in_" + T + "[l];",
             f"GS_V({T}, {U}) v = gs_vload({T}, {U}, in_{T} + 300);"]
        lines += put(T, U, f"gs_vload_m({T}, {U}, ip, o * 9, 200, mm)")
        lines += put(T, U, f"gs_vload_m({T}, {U}, ip, 197, 200, mp)")
        lines += [f"gs_vstore_m({T}, {U}, bp, o * 9, 200, mm, v);", f"gs_vstore_m({T}, {U}, bp, 197, 200, mp, v);",
                  f"gs_t_put(buf, 200, sizeof(buf[0]), {fl});"]
        P.test(f"load_m_{T}_{U}", lines)
        # Lanes one at a time.
        P.test(f"getset_{T}_{U}", pre + [a, b, f"{ct} g[64];",
                                        f"for (int l = 0; l < W; l++) g[l] = gs_vget({T}, {U}, a, l);",
                                        f"gs_t_put(g, W, sizeof(g[0]), {fl});",
                                        f"gs_vset({T}, {U}, a, o % W, in_{T}[o + 400]);",
                                        f"gs_vset({T}, {U}, a, W - 1, gs_vget({T}, {U}, b, 0));",
                                        # Lane by lane around a call, as the lowering calls a function.
                                        f"for (int l = 0; l < W; l++) gs_vset({T}, {U}, b, l, ({ct})gs_t_call((double)gs_vget({T}, {U}, a, l)));"]
               + put(T, U, "a") + put(T, U, "b"))
        # Fields of struct elements: s bytes each, the field o2 bytes in.
        for s, o2 in ((g.BITS[T] // 8, 0), (24, 4), (40, 16)):
            sz = g.BITS[T] // 8
            if o2 % sz:
                o2 = sz
            lines = pre + [f"unsigned char sb[64 * {s} + 64], db[64 * {s} + 64];",
                           f"for (int l = 0; l < (int)sizeof(sb); l++) sb[l] = (unsigned char)(in_u8[(l + o) % 400] ^ l);",
                           "memcpy(db, sb, sizeof(db));",
                           f"GS_V({T}, {U}) v = gs_vload({T}, {U}, in_{T} + 300 + o);"] + \
                mask_from("mm", "((l * 5 + o) % 3) != 0") + mask_from("mp", "l < 2 && ((l + o) & 1)")
            n = f"(W + 2)"
            lines += put(T, U, f"gs_vloadf({T}, {U}, sb, {s}, {o2}, 1)")
            lines += put(T, U, f"gs_vloadf_m({T}, {U}, sb, {s}, {o2}, 1, {n}, mm)")
            lines += put(T, U, f"gs_vloadf_m({T}, {U}, sb, {s}, {o2}, W, {n}, mp)")
            lines += [f"gs_vstoref({T}, {U}, db, {s}, {o2}, 0, v);",
                      f"gs_vstoref_m({T}, {U}, db, {s}, {o2}, 1, mm, gs_vneg({T}, {U}, v));",
                      "gs_t_put(db, (int)sizeof(db), 1, 0);"]
            P.test(f"field{s}_{T}_{U}", lines)
        # Gathers, by every index type: the lanes that are on only.
        for IT in g.INTS:
            nmax = 100
            lines = pre + [f"{g.CT[IT]} ik[64];",
                           f"for (int l = 0; l < W; l++) ik[l] = ({g.CT[IT]})(((l * 5 + o) % 3) != 0 ? "
                           f"(in_u8[l + o * 3] % {nmax}) : 1000003);",
                           f"GS_V({IT}, {U}) ix = gs_vload({IT}, {U}, ik);"] + \
                mask_from("mm", "((l * 5 + o) % 3) != 0") + \
                [f"unsigned char sb[{nmax} * 24 + 32];",
                 f"for (int l = 0; l < (int)sizeof(sb); l++) sb[l] = (unsigned char)(in_u8[(l + o) % 400] + l);",
                 f"const {ct} *gp = in_{T};", "const unsigned char *gsb = sb;",
                 f"gs_vidx({IT}, {U}, ix, {nmax}, mm, \"f\", 1);"]
            lines += put(T, U, f"gs_vsel({T}, {U}, mm, gs_vgather({T}, {U}, gp, {nmax}, {IT}, ix, mm), gs_vzero({T}, {U}))")
            lines += put(T, U, f"gs_vsel({T}, {U}, mm, gs_vgather({T}, {U}, gsb + 1, {nmax}, {IT}, ix, mm), gs_vzero({T}, {U}))")
            lines += put(T, U, f"gs_vsel({T}, {U}, mm, gs_vgatherf({T}, {U}, gsb, {nmax}, 24, 8, {IT}, ix, mm), gs_vzero({T}, {U}))")
            P.test(f"gather_{T}_{IT}_{U}", lines)
    # Conversions, casts and float casts.
    for F, T in g.domain("conv"):
        if g.isf(F) and not g.isf(T):
            continue   # C leaves a float out of the integer's range undefined; gs_vf2i is the cast
        P.test(f"conv_{F}_{T}_{U}", pre + [ld(F, U, "x", offs.format(k=7))] + put(T, U, f"gs_vconv({F}, {T}, {U}, x)"))
    for F, T in g.domain("cast"):
        P.test(f"cast_{F}_{T}_{U}", pre + [ld(F, U, "x", offs.format(k=9))] + put(T, U, f"gs_vcast({F}, {T}, {U}, x)"))
    for F, T in g.domain("f2i"):
        P.test(f"f2i_{F}_{T}_{U}", pre + [ld(F, U, "x", offs.format(k=7)),
                                         f"GS_V({F}, {U}) y = gs_vload({F}, {U}, in_{F} + (o * 29) % 120);"] +
               put(T, U, f"gs_vf2i({F}, {T}, {U}, x)") + put(T, U, f"gs_vf2i({F}, {T}, {U}, y)"))
    for (F,) in g.domain("lin2f"):
        P.test(f"lin2f_{F}_{U}", pre + ["int64_t lb = in_i64[o * 13 + 5];", "int64_t sb = in_i32[o * 3];"] +
               put(F, U, f"gs_vlin2f({F}, {U}, lb, 1)") + put(F, U, f"gs_vlin2f({F}, {U}, sb, 3)"))
    for (F,) in g.domain("q2f"):
        P.test(f"q2f_{F}_{U}", pre + [ld("i64", U, "x", offs.format(k=7)), ld("i32", U, "y", offs.format(k=3)),
                                     f"GS_V(i64, {U}) z = gs_vconv(i32, i64, {U}, y);"] +
               put(F, U, f"gs_vq2f({F}, {U}, x)") + put(F, U, f"gs_vq2f({F}, {U}, z)"))
    # Masks.
    body = pre + [ld(mi, U, "p", offs.format(k=1)), ld(mi, U, "q", offs.format(k=2)),
                  ld(mi, U, "r", offs.format(k=3)), f"GS_VM({U}) a = gs_vlt({mi}, {U}, p, q);",
                  f"GS_VM({U}) b = gs_vlt({mi}, {U}, q, r);", f"GS_VM({U}) t = gs_vmtrue({U});",
                  f"GS_VM({U}) f = gs_vmfalse({U});", "uint8_t c = (uint8_t)(o & 1);"]
    for e in ("gs_vmand(U, a, b)", "gs_vmor(U, a, b)", "gs_vmxor(U, a, b)", "gs_vmnot(U, a)",
              "gs_vmandn(U, a, b)", "gs_vmsel(U, a, b, t)", "gs_vmsel(U, b, f, a)", "t", "f",
              "gs_vmsplat(U, c)"):
        body += putm(U, e.replace("U", str(U)))
    body += [f"{{ uint8_t an[4] = {{ (uint8_t)gs_vany({U}, a), (uint8_t)gs_vany({U}, f), "
             f"(uint8_t)gs_vany({U}, t), (uint8_t)gs_vany({U}, gs_vmand({U}, a, b)) }}; gs_t_put(an, 4, 1, 0); }}",
             "{ uint8_t mg[64]; for (int l = 0; l < W; l++) mg[l] = (uint8_t)gs_vmget(" + str(U) + ", a, l); gs_t_put(mg, W, 1, 0); }",
             f"gs_vmset({U}, a, o % W, 1);", f"gs_vmset({U}, b, (o * 3) % W, 0);"]
    body += putm(U, "a") + putm(U, "b")
    P.test(f"masks_{U}", body)
    return P


def program(prefix, P, rng):
    # As the compiler puts it in a program that gathers.
    out = [prefix, "#include <math.h>\n#if GS_SPMD && GS_VGATHER_NATIVE\n#include <immintrin.h>\n#endif\n", STUBS]
    for T in g.TYPES:
        vs = values(T, rng)
        out.append(f"static {g.CT[T]} in_{T}[{N}] = {{ {', '.join(clit(T, v) for v in vs)} }};\n")
    out.append(f"#define ED {len(EDGES)}\n")
    for T in ("f32", "f64"):
        out.append(f"static const {g.CT[T]} ed_{T}[ED] = {{ {', '.join(clit(T, v) for v in EDGES)} }};\n")
    out += P.lines
    out.append("int main(void) {\n" + "".join(f"    {fn}();\n" for fn, _ in P.tests) + "    return 0;\n}\n")
    return "".join(out)


def runtime_prefix(exe, work):
    probe = work / "probe.goose"
    tc.write_text(probe, PROBE)
    c = work / "probe.c"
    # Built against a separate runtime, whose functions the stubs define.
    r = subprocess.run([str(exe), "-O2", "-o", str(c), str(probe)], capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"goose failed on the probe: {r.stderr}")
    text = c.read_text(encoding="utf-8")
    mark = "/* ==== runtime_lanes.h ==== */\n"
    at = text.find(mark)
    if at < 0:
        sys.exit("the probe's C holds no runtime_lanes.h: was its loop lowered?")
    # The header under test is the source tree's, which the compiler embeds
    # only once rebuilt; the unit each program tests is its own to choose.
    lanes = (ROOT / "src" / "runtime" / "runtime_lanes.h").read_text(encoding="utf-8")
    head = re.sub(r"(?m)^#define GS_LANES_\w+ 1\n", "", text[:at])
    return head, lanes


def main():
    tc.setup_console()
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe")
    ap.add_argument("--levels", default="128,256,512")
    ap.add_argument("--units", default="8,16,32,64")
    ap.add_argument("--cc", default="clang,v145", help="compilers of the intrinsics (clang, v145)")
    ap.add_argument("--keep", metavar="DIR", help="work directory (default build/spmd_layer)")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--jobs", type=int, default=8)
    args = ap.parse_args()
    exe = tc.find_goose(args.exe)
    work = Path(args.keep or ROOT / "build" / "spmd_layer")
    work.mkdir(parents=True, exist_ok=True)
    head, lanes = runtime_prefix(exe, work)
    clang = tc.find_clang_c()
    if not clang:
        sys.exit("no clang: the reference is clang's vector extensions")
    ccs = tc.find_ccs()
    names = [c.strip() for c in args.cc.split(",") if c.strip()]
    units = [int(u) for u in args.units.split(",")]
    builds = []   # (level, unit, label, cc, defines, flags)
    for V in (int(v) for v in args.levels.split(",")):
        for U in units:
            builds.append((V, U, "ref", clang, ["GS_SPMD_INTRIN=0"], FLAGS["clang"][V]))
            for n in names:
                if n == "clang":
                    builds.append((V, U, "clang", clang, ["GS_SPMD_INTRIN=1"], FLAGS["clang"][V]))
                elif n in ccs and ccs[n].style == "msvc":
                    builds.append((V, U, n, ccs[n], [], FLAGS["v145"][V]))
                else:
                    sys.exit(f"no C compiler {n}")
    srcs = {}
    total = 0
    for V, U in sorted({(b[0], b[1]) for b in builds}):
        P = build_tests(V, U)
        src = work / f"layer{V}_{U}.c"
        prefix = head + f"#define GS_LANES_UNITS 1\n#define GS_LANES_U{U} 1\n" + "/* ==== runtime_lanes.h ==== */\n" + lanes + "\n"
        tc.write_text(src, program(prefix, P, random.Random(args.seed)))
        srcs[(V, U)] = (src, P)
        total += len(P.tests)
    print(f"{total} tests over {len(srcs)} level and unit pairs")

    def one(b):
        V, U, label, cc, defines, flags = b
        exe_path = work / f"layer{V}_{U}-{label}{tc.EXE_SUFFIX}"
        ok, log = cc.compile(srcs[(V, U)][0], exe_path, opt=2, defines=defines, extra=flags, warn="off")
        if not ok:
            return b, None, f"build failed\n{log[-3000:]}"
        r = subprocess.run([str(exe_path)], capture_output=True, text=True)
        if r.returncode:
            return b, None, f"exit {r.returncode}: {(r.stdout + r.stderr)[-500:]}"
        expected = len(srcs[(V, U)][1].tests)
        actual = len(r.stdout.splitlines())
        if actual != expected:
            return b, None, f"got {actual} test results, expected {expected}"
        return b, r.stdout, ""

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        results = list(pool.map(one, builds))
    refs = {(b[0], b[1]): out for b, out, _ in results if b[2] == "ref"}
    bad = 0
    for (V, U, label, cc, defines, flags), out, err in results:
        if out is None:
            print(f"FAIL {V}/{U} {label}: {err}")
            bad += 1
            continue
        if label == "ref":
            continue
        ref = refs.get((V, U))
        if ref is None:
            print(f"FAIL {V}/{U}: no reference")
            bad += 1
            continue
        rl, ol = ref.splitlines(), out.splitlines()
        diffs = [x.split()[0] for x, y in zip(rl, ol) if x != y]
        if diffs:
            bad += 1
            print(f"FAIL {V}/{U} {label}: {len(diffs)} of {len(rl)} differ: {' '.join(diffs[:40])}")
        else:
            print(f"ok {V}/{U} {label}: {len(rl)} tests")
    return 1 if bad else 0


if __name__ == "__main__":
    raise SystemExit(main())
