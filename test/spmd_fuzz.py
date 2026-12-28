#!/usr/bin/env python3
"""Differential fuzzing of the `simd for` lane lowering (docs/design/
child_threads.md §4.11). Each program has a kernel with one `simd for` whose
body is drawn from a grammar over the number types and bool, locals and
assignments, if/else nests and if-values, while loops bounded by a counter,
inner for loops with uniform and data-dependent bounds, `loop` with break,
break and continue of inner loops, continue of the simd loop, && and ||,
arithmetic, bit operations, shifts, casts (float to integer included),
integer division with divisors nonzero by construction, reads of captured
arrays and slices at i, i + c and i - c, guarded reads past those margins,
gathers at `x % a.len`, writes to several outputs, inlined helpers with early
returns, std's min, max and abs, math's sqrt, and float structs used as
values. Inputs mix ordinary and edge values (NaN, infinities, denormals, -0.0,
type minima and maxima) and the kernel runs at lengths around 4, 8 and 16
lanes, so the vector loop, its masks and the scalar remainder all run. Three
programs in ten have the loop as a `par simd for`, whose chunks are lowered
the same way: those run on the pool's threads, and for three in four of
them on 2, 3 or 7 threads (GOOSE_THREADS), so that a chunk is long enough
for its vector loop.

The C of each program is emitted once and built with clang at /O2 several
ways: -DGS_SPMD=0 (the scalar loop alone) at the default level as the
reference, the same at /arch:AVX2 and /arch:AVX512, GS_SPMD left on at the
three levels, and the scalar loop at /Od. Each level's builds cap the
versions of a function with a `simd for` at that level (-DGS_SIMD), so that
they run its lanes on any machine, and one more lowered build is the default
one, whose functions choose a version at run time. The lowered builds are over the
lane layer's vector extensions under clang and its x86 intrinsics under MSVC
(--cc clang,v145) and gcc; --intrin adds clang's and gcc's over the other
layer (-DGS_SPMD_INTRIN=1 and =0). Every build must print the
same checksums of the outputs' bits, and abort the same way: exactly, for a
program tagged as having at most one aborting iteration; only in that it
aborts and with which exit code, where several iterations may abort. A
mismatch is the lowering's where only lowered builds disagree, and the
scalar builds' (the C compiler's, or Goose's scalar code) otherwise.

  python test/spmd_fuzz.py [--exe build/Release/goose.exe] [--seed 1] [--count 500]
                           [--jobs N] [--features stage1] [--keep-failing DIR]
  python test/spmd_fuzz.py --print SEED [--features ...]
  python test/spmd_fuzz.py --check FILE...
  python test/spmd_fuzz.py --reduce build/spmd_fuzz/failing/s123/p.goose

--features takes a comma-separated list of the names in FEATURES (and the
number types), a preset (`all`, `stage1`), and `-name` to remove one:
`--features stage1,-loop`. A list naming no type keeps every type, and one
naming no loop form keeps every form.

With GOOSE_SPMD_REPORT=1 the compiler reports for each `simd for` whether it
was lowered; the summary counts those reports, so that a run shows whether it
exercised the lowering or the fallback.
"""

import argparse
import concurrent.futures
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import threading
import time
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import toolchain as tc  # noqa: E402

INTS = ["i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64"]
FLOATS = ["f32", "f64"]
NUMS = INTS + FLOATS
BITS = {"i8": 8, "i16": 16, "i32": 32, "i64": 64, "u8": 8, "u16": 16, "u32": 32, "u64": 64,
        "f32": 32, "f64": 64}
STRUCTS = {"V3f": ("f32", ["x", "y", "z"]), "V2d": ("f64", ["x", "y"]), "V2i": ("i32", ["x", "y"])}

FEATURES = {
    "if": "if / else if / else statements",
    "ifvalue": "if used as a value",
    "while": "while loops bounded by a counter, with data-dependent conditions",
    "for": "inner for loops over ranges, uniform and data-dependent bounds",
    "loop": "loop { } left by break",
    "break": "break and continue of inner loops",
    "continue": "continue of the simd loop itself",
    "logic": "&&, || and !",
    "bits": "& | ^ ~ and their compound forms",
    "shift": "<< and >> with counts of any integer type",
    "cast": "as and as! between integers, and f64 to f32",
    "fcast": "float to integer casts",
    "bool": "bool locals, inputs and outputs",
    "offset": "reads at i + c and i - c, and slices at an offset",
    "guarded": "reads past the loop's margins under a guard",
    "gather": "reads at computed indices kept in range with %",
    "div": "integer / and % (divisors nonzero by construction)",
    "fmod": "float %",
    "call": "helper functions with early returns, inlined",
    "std": "std's min, max and abs",
    "sqrt": "math's sqrt",
    "struct": "small structs of floats used as values",
    "count": "the loop form `simd for i in n`",
    "range": "the loop form `simd for i in a..b`",
    "elemfor": "the loop form `simd for &x, i in out`",
    "valfor": "the loop form `simd for x, i in in`",
    "abort1": "a tagged minority with one out-of-range read in one iteration",
    "abortn": "a tagged minority whose division or gather may abort in several iterations",
    "edge": "edge input values (NaN, infinities, denormals, -0.0, minima, maxima)",
    "ref": "helpers that take a number by reference, bound to locals, fields and the loop's element",
    "array": "fixed arrays as locals of the body, at indices uniform and not",
    "aos": "inputs and outputs that are arrays of structs",
    "istruct": "a struct of integers used as a value",
    "structeq": "== and != of struct values",
    "lanemath": "floor, ceil and trunc, and round, which is called lane by lane",
    "bitcast": "a float's bits as an integer and back",
    "results": "helpers of two results (which run lane by lane)",
    "match": "match on an integer of the lanes (which runs lane by lane)",
    "narrow": "64-bit integers of known ranges around 2^31 and 2^32: masks, remainders, shifts, const "
              "tables, clamps, counters under guards, bounds and loop ranges known only at run time",
    "par": "the loop as a `par simd for`, in three programs of ten",
    "parall": "the loop as a `par simd for` in every program (in no preset)",
    "reduce": "reductions: captured variables under one compound operator, min or max, a float's a "
              "`reduce var`, in half of the programs, at lengths about 256, 4096 and more",
    "reduceall": "reductions in every program (in no preset)",
}
FORMS = ["count", "range", "elemfor", "valfor"]
# What stage 2 of the lowering added to the grammar (docs/design/
# child_threads.md §7.1).
STAGE2 = {"ref", "array", "aos", "istruct", "structeq", "lanemath", "bitcast", "results", "match"}
# What the 64-bit stage added: the ranges bounds-check elimination proves,
# which decide the lanes a 64-bit integer is computed in.
STAGE3 = {"narrow"}
# What followed it: the chunks of a `par simd for` lowered as a `simd for` is.
STAGE4 = {"par", "parall"}
# And the reductions, which accumulate in lanes.
STAGE5 = {"reduce", "reduceall"}
# Values at and around the edges of 32 bits, for 64-bit integers.
EDGE32 = [2147483647, 2147483648, 2147483649, -2147483647, -2147483648, -2147483649, 4294967295,
          4294967296, 4294967297, -4294967296, 1073741824, 1073741823, 2147483646]
PRESETS = {
    "all": (set(FEATURES) | set(NUMS)) - {"parall", "reduceall"},
    # docs/design/child_threads.md §7.1 stage 1: no calls, structs, gathers,
    # integer division or sequence forms of the loop.
    "stage1": (set(FEATURES) | set(NUMS)) - STAGE2 - {"call", "std", "sqrt", "fmod", "struct", "gather",
                                                      "div", "elemfor", "valfor"}
    - STAGE3 - STAGE4 - STAGE5,
    # Everything stage 2 lowers, which is the whole grammar.
    "stage2": (set(FEATURES) | set(NUMS)) - {"parall", "reduceall"},
    # The grammar as it was before stage 2's additions.
    "grammar1": (set(FEATURES) | set(NUMS)) - STAGE2 - STAGE3 - STAGE4 - STAGE5,
}


def parse_features(spec):
    tokens = [t.strip() for t in spec.split(",") if t.strip()]
    feats = set()
    explicit = False
    if not tokens or tokens[0].startswith("-"):
        feats = set(PRESETS["all"])
    for t in tokens:
        if t.startswith("-"):
            name = t[1:]
            if name not in FEATURES and name not in NUMS:
                sys.exit(f"unknown feature: {name}")
            feats.discard(name)
        elif t in PRESETS:
            feats |= PRESETS[t]
        elif t in FEATURES or t in NUMS:
            feats.add(t)
            explicit = True
        else:
            sys.exit(f"unknown feature: {t} (known: {', '.join(sorted(FEATURES))}, the number "
                     f"types, {', '.join(PRESETS)})")
    if explicit and not any(t in feats for t in NUMS):
        feats |= set(NUMS)
    if explicit and not any(f in feats for f in FORMS):
        feats |= set(FORMS)
    if not any(t in feats for t in NUMS):
        sys.exit("--features leaves no number type")
    if not any(f in feats for f in FORMS):
        sys.exit("--features leaves no loop form")
    return feats


def is_int(t):
    return t in INTS


def is_float(t):
    return t in FLOATS


def signed(t):
    return t[0] == "i"


def int_range(t):
    b = BITS[t]
    return (-(1 << (b - 1)), (1 << (b - 1)) - 1) if signed(t) else (0, (1 << b) - 1)


def implicit(s, t):
    """Whether a value of type s converts to t implicitly (spec §6.3)."""
    if s == t:
        return True
    if s in INTS and t in FLOATS:
        return True
    if s == "f32" and t == "f64":
        return True
    if s in INTS and t in INTS:
        if signed(s) == signed(t):
            return BITS[t] > BITS[s]
        return not signed(s) and signed(t) and BITS[t] > BITS[s]
    return False


def f32_bits(v):
    return struct.unpack("<I", struct.pack("<f", v))[0]


def f64_bits(v):
    return struct.unpack("<Q", struct.pack("<d", v))[0]


EDGE_FLOATS = [0.0, -0.0, float("inf"), float("-inf"), 1.0, -1.0, 0.5, 2.0 ** 63, -(2.0 ** 63),
               2.0 ** 64, 2.0 ** 31, -(2.0 ** 31), 2.0 ** 32, 255.5, -128.5, 65535.9, 2.0 ** 24 + 2,
               1e30, -1e-30]
EDGE_F32 = sorted({f32_bits(v) for v in EDGE_FLOATS} | {0x7FC00000, 0xFFC00000, 0x7FC00001, 1,
                                                         0x80000001, 0x7F7FFFFF, 0x00800000})
EDGE_F64 = sorted({f64_bits(v) for v in EDGE_FLOATS} | {0x7FF8000000000000, 0xFFF8000000000000,
                                                         0x7FF8000000000001, 1, 0x8000000000000001,
                                                         0x7FEFFFFFFFFFFFFF, 0x0010000000000000,
                                                         0x43DFFFFFFFFFFFFF, 0xC3E0000000000001})
FLOAT_LITS = ["0.0", "0.5", "1.0", "2.0", "3.0", "0.25", "(-1.5)", "(-0.0)", "100.0", "0.1",
              "1000000.0", "(-7.75)", "65536.0", "1.0e10", "(-3.0e9)", "1.0e30", "0.001"]


def lit_text(v):
    return f"({v})" if v < 0 else str(v)


class Var:
    __slots__ = ("name", "type", "mut")

    def __init__(self, name, type_, mut):
        self.name, self.type, self.mut = name, type_, mut


class Ctx:
    """Where a statement or expression is generated: the kernel's loop body or
    a helper's body, the variables in scope, and the loops and ifs around."""

    def __init__(self, mode, ret=None):
        self.mode = mode
        self.ret = ret
        self.locals_of_type = {}   # a helper's converted parameters, by type
        self.params = []
        self.scopes = [[]]
        self.loops = 0      # inner loops around, inside the body
        self.ifdepth = 0    # ifs around, inside the innermost loop (or the body)
        self.depth = 0      # nesting of control flow

    def push(self):
        self.scopes.append([])

    def pop(self):
        self.scopes.pop()

    def add(self, v):
        self.scopes[-1].append(v)

    def visible(self):
        for s in self.scopes:
            yield from s

    def mutables(self):
        return [v for v in self.visible() if v.mut]


class Program:
    def __init__(self, seed, text, abort, form):
        self.seed, self.text, self.abort, self.form = seed, text, abort, form


class Gen:
    def __init__(self, seed, feats):
        self.seed = seed
        self.r = random.Random(seed)
        self.f = feats
        # Drawn apart from the program's own stream, which a seed keeps.
        self.par = "parall" in feats or ("par" in feats and random.Random(seed * 7919 + 13).random() < 0.3)
        # And so are the reductions.
        self.rr = random.Random(seed * 7919 + 29)
        self.reds = []          # (name, type, operator, initial value)
        self.steady = []        # the same, and the value accumulated
        self.reduce = "reduceall" in feats or ("reduce" in feats and self.rr.random() < 0.5)
        # A body of little more than its reductions is written out several
        # times over (Spmd::Copies).
        self.short = self.reduce and self.rr.random() < 0.5
        self.n = 0
        self.types = [t for t in NUMS if t in feats]
        self.ints = [t for t in self.types if is_int(t)]
        self.floats = [t for t in self.types if is_float(t)]
        self.structs = [s for s, (ft, _) in STRUCTS.items()
                        if "struct" in feats and ft in self.types and (s != "V2i" or "istruct" in feats)]
        self.helpers = []       # (name, param types, result type)
        self.refhelpers = []    # (name, the reference parameter's type, the other's)
        self.multihelpers = []  # (name, param types, result types)
        self.refnames = set()   # reference parameters in scope: a generic takes a copy
        self.inputs = []        # (name, element type)
        self.outputs = []
        self.slices = []        # (name, element type, offset)
        self.tables = []        # (name, element type, length)
        self.uniforms = []      # (name, type)
        self.abort = "none"
        self.abort_placed = 0
        self.elem = None        # the element binder of a sequence form: (name, type, array)
        self.margin_hi = 0      # reads at i + c are in range for c <= margin_hi
        self.margin_lo = 0      # and at i - c for c <= margin_lo
        self.budget = 0
        self.maxdepth = 3

    def name(self, p):
        self.n += 1
        return f"{p}{self.n}"

    def has(self, *names):
        return all(n in self.f for n in names)

    def pick(self, weighted):
        total = sum(w for _, w in weighted)
        x = self.r.random() * total
        for item, w in weighted:
            x -= w
            if x < 0:
                return item
        return weighted[-1][0]

    # --- literals ------------------------------------------------------------

    def lit(self, t, cmp=False):
        r = self.r
        if t == "bool":
            return r.choice(["true", "false"])
        if is_float(t):
            return r.choice(FLOAT_LITS)
        lo, hi = int_range(t)
        if not cmp and "narrow" in self.f and BITS[t] == 64 and r.random() < 0.1:
            return lit_text(r.choice([v for v in EDGE32 if lo <= v <= hi]))
        if cmp:
            # Inside the type's range, so that no comparison is decided by the
            # type alone (spec §6.1: a warning, or an error past the range).
            return lit_text(r.choice([v for v in range(-5, 10) if lo < v < hi]))
        if r.random() < 0.12:
            return lit_text(r.choice([lo, hi, lo + 1, hi - 1] if lo < 0 else [hi, hi - 1, 0, 1]))
        return lit_text(r.randint(max(lo, -8), min(hi, 15)))

    # --- expressions ---------------------------------------------------------
    #
    # expr returns (text, kind): kind "exact" is an expression of type t, "widen"
    # one of a type that converts to t implicitly, "lit" a literal that adapts.
    # Two operands of a binary operator reach one type when at least one of them
    # is exact (spec §6.1), so the generator never pairs two that are not.

    def expr(self, ctx, t, d, exact=False):
        if t == "bool":
            return self.bexpr(ctx, d), "exact"
        if t in STRUCTS:
            return self.sexpr(ctx, t, d), "exact"
        if d <= 0 or self.r.random() < 0.25:
            return self.leaf(ctx, t, exact)
        f = self.f
        opts = [("arith", 6)]
        if is_int(t):
            if "div" in f:
                opts.append(("div", 1.5))
            if "shift" in f:
                opts.append(("shift", 1.5))
            if "bits" in f:
                opts.append(("bitnot", 0.4))
            if "cast" in f or "fcast" in f:
                opts.append(("cast", 2))
            if "std" in f:
                opts.append(("minmax", 1))
            if "istruct" in f and any(STRUCTS[s][0] == t for s in self.structs):
                opts.append(("field", 1))
        if signed(t) or is_float(t):
            opts.append(("neg", 0.6))
            if "std" in f:
                opts.append(("abs", 0.6))
        if is_float(t):
            if "sqrt" in f:
                opts.append(("sqrt", 1))
            if "lanemath" in f:
                opts.append(("lanemath", 1.2))
            if "bitcast" in f and "u32" in self.types and "u64" in self.types:
                opts.append(("ofbits", 0.5))
            if "fmod" in f:
                opts.append(("fmod", 0.4))
            if "std" in f:
                opts.append(("minmax", 1))
            if t == "f32" and "cast" in f and "f64" in self.types:
                opts.append(("cast", 1))
            for s in self.structs:
                if STRUCTS[s][0] == t:
                    opts.append(("field", 1))
        if "narrow" in f and t in ("i64", "u64"):
            opts.append(("ranged", 4))
        if "ifvalue" in f:
            opts.append(("ifval", 1.2))
        if "call" in f and any(h[2] == t for h in self.helpers):
            opts.append(("call", 4))
        kind = self.pick(opts)
        return getattr(self, "x_" + kind)(ctx, t, d - 1), "exact"

    def x_ranged(self, ctx, t, d):
        """A 64-bit integer whose range the compiler can know: at times inside
        32 bits, at times just past them."""
        r = self.r
        kind = r.randint(0, 7)
        e, _ = self.expr(ctx, t, d, exact=True)
        if kind == 0:
            return f"({e} & {r.choice([255, 7, 65535, 2147483647, 4294967295, 2147483648, 1073741823])})"
        if kind == 1:
            return f"({e} % {r.choice([8, 256, 1000, 2147483647, 2147483648, 4294967296])})"
        if kind == 2:
            return f"({e} >> {r.choice([33, 32, 31, 40, 48, 1])})"
        if kind == 3:
            # A const table's contents: small, or around 2^31.
            ix = f"(({e} & 7) as! i64)" if t == "u64" else f"({e} & 7)"
            if t == "u64":
                return f"KTU[{ix}]"
            tb = r.choice(["KTA", "KTA", "KTB", "KTC"])
            return f"(KTC[{ix}] as i64)" if tb == "KTC" else f"{tb}[{ix}]"
        if kind == 4 and t == "i64":
            # Sums and products of narrower integers, widened.
            st = r.choice([x for x in ("i32", "i16", "u8", "u16", "u32", "i8") if x in self.ints] or ["i64"])
            if st != "i64":
                a, _ = self.expr(ctx, st, 1, exact=True)
                b, _ = self.expr(ctx, st, 1, exact=True)
                op = r.choice(["+", "-", "*", "+"])
                return f"(({a} as i64) {op} ({b} as i64))"
        if kind == 5 and t == "i64":
            lo = r.choice([0, -5, -2147483648, -2147483649, 1])
            hi = r.choice([255, 2147483647, 2147483648, 4294967295, 100])
            return f"(if {e} < {lo} {{ {lo} }} else if {e} > {hi} {{ {hi} }} else {{ {e} }})"
        if kind == 6:
            # A table read at an index another table gives.
            ix = f"(({e} & 7) as! i64)" if t == "u64" else f"({e} & 7)"
            inner = f"(KTC[{ix}] {r.choice(['+ 0', '+ 1', '* 1', '& 7', '- 1'])})"
            out = f"KTA[{inner} & 15]" if r.random() < 0.5 else f"KTD[{inner} & 7]"
            return f"({out} as! u64)" if t == "u64" else out
        b, _ = self.expr(ctx, t, 1, exact=True)
        return f"(({e} & {r.choice([4095, 65535, 1048575])}) {r.choice(['+', '*', '-'])} ({b} & {r.choice([255, 65535, 2047])}))"

    def x_arith(self, ctx, t, d):
        ops = ["+", "-", "*"]
        if is_int(t) and "bits" in self.f:
            ops += ["&", "|", "^"]
        if is_float(t):
            ops += ["/"]
        op = self.r.choice(ops)
        a, ka = self.expr(ctx, t, d)
        b, kb = self.expr(ctx, t, d, exact=ka != "exact")
        if self.r.random() < 0.5 and ka == "exact":
            a, b = b, a
        return f"({a} {op} {b})"

    def divisor(self, ctx, t, d):
        e, _ = self.expr(ctx, t, d, exact=True)
        if self.abort == "many" and self.r.random() < 0.3:
            self.abort_placed += 1
            return f"({e} & 3)"
        if signed(t) and self.r.random() < 0.3:
            return f"(-(({e} & 7) + 2))"
        return f"(({e} & 7) + 1)"

    def x_div(self, ctx, t, d):
        a, _ = self.expr(ctx, t, d)
        return f"({a} {self.r.choice(['/', '%'])} {self.divisor(ctx, t, d)})"

    def x_shift(self, ctx, t, d):
        a, _ = self.expr(ctx, t, d, exact=True)
        if self.r.random() < 0.4:
            c = str(self.r.randint(0, BITS[t] - 1))
        else:
            c, _ = self.expr(ctx, self.r.choice(self.ints), d, exact=True)
        return f"({a} {self.r.choice(['<<', '>>'])} {c})"

    def x_bitnot(self, ctx, t, d):
        a, _ = self.expr(ctx, t, d, exact=True)
        return f"(~{a})"

    def x_neg(self, ctx, t, d):
        a, _ = self.expr(ctx, t, d, exact=True)
        return f"(-{a})"

    def generic_arg(self, ctx, t, d):
        """An argument for one of std's generic functions. A generic binds the
        argument's exact type, reference or not (spec §3.8), so the `&x`
        binder would instantiate abs or min at a reference type: copy it."""
        a, _ = self.expr(ctx, t, d, exact=True)
        if a == "x" and self.elem and self.elem[2][0] == "o":
            return "copy(x)"
        if a in self.refnames:
            return f"copy({a})"
        return a

    def x_abs(self, ctx, t, d):
        return f"abs({self.generic_arg(ctx, t, d)})"

    def x_minmax(self, ctx, t, d):
        a = self.generic_arg(ctx, t, d)
        b = self.generic_arg(ctx, t, d)
        return f"{self.r.choice(['min', 'max'])}({a}, {b})"

    def x_sqrt(self, ctx, t, d):
        a, _ = self.expr(ctx, t, d, exact=True)
        return f"sqrt({a})"

    def x_lanemath(self, ctx, t, d):
        return f"{self.r.choice(['floor', 'ceil', 'trunc', 'round', 'round'])}({self.generic_arg(ctx, t, d)})"

    def x_ofbits(self, ctx, t, d):
        a, _ = self.expr(ctx, "u32" if t == "f32" else "u64", d, exact=True)
        return f"{t}_of_bits({a})"

    def x_fmod(self, ctx, t, d):
        a, _ = self.expr(ctx, t, d, exact=True)
        b, _ = self.expr(ctx, t, d, exact=True)
        return f"({a} % {b})"

    def x_cast(self, ctx, t, d):
        if is_float(t):
            srcs = ["f64"]
        else:
            srcs = []
            if "cast" in self.f:
                srcs += [s for s in self.ints if not implicit(s, t)]
            if "fcast" in self.f:
                srcs += self.floats
        if not srcs:
            return self.x_arith(ctx, t, d)
        s = self.r.choice(srcs)
        a, _ = self.expr(ctx, s, d, exact=True)
        return f"({a} {self.r.choice(['as', 'as!'])} {t})"

    def x_ifval(self, ctx, t, d):
        c = self.cond(ctx, d)
        a, _ = self.expr(ctx, t, d, exact=True)
        b, kb = self.expr(ctx, t, d)
        if kb == "widen":
            b, _ = self.expr(ctx, t, d, exact=True)
        if self.r.random() < 0.25:
            c2 = self.cond(ctx, d)
            e, _ = self.expr(ctx, t, d, exact=True)
            return f"(if {c} {{ {a} }} else if {c2} {{ {e} }} else {{ {b} }})"
        return f"(if {c} {{ {a} }} else {{ {b} }})"

    def x_call(self, ctx, t, d):
        name, params, _ = self.r.choice([h for h in self.helpers if h[2] == t])
        args = [self.expr(ctx, p, d)[0] for p in params]
        return f"{name}({', '.join(args)})"

    def x_field(self, ctx, t, d):
        s = self.r.choice([s for s in self.structs if STRUCTS[s][0] == t])
        field = self.r.choice(STRUCTS[s][1])
        sv = [v for v in ctx.visible() if v.type == s]
        if "aos" in self.f and ctx.mode == "kernel":
            sa = [a for a, et in self.inputs + self.outputs_readable() if et == s]
            if sa and self.r.random() < 0.5:
                return f"{self.read(ctx, self.r.choice(sa))}.{field}"
        if sv and self.r.random() < 0.6:
            return f"{self.r.choice(sv).name}.{field}"
        return f"({self.sexpr(ctx, s, d)}).{field}"

    def array_index(self, ctx, v):
        """An index into an array local: a literal, a counter or a value
        every lane shares, or one of each lane's own, kept in range."""
        r = self.r
        n = int(v.type.split(":")[2])
        k = r.random()
        if k < 0.4:
            return str(r.randint(0, n - 1))
        counters = [c for c in ctx.visible() if c.name[0] == "j" or c.name.startswith("k_i")]
        if counters and k < 0.85:
            c = r.choice(counters)
            return f"({c.name} & {n - 1})" if c.type != "u64" else f"(({c.name} & {n - 1}) as! i64)"
        gt = r.choice(self.ints)
        e, _ = self.expr(ctx, gt, 1, exact=True)
        return f"(({e} & {n - 1}) as! i64)" if gt == "u64" else f"({e} & {n - 1})"

    def slit(self, s):
        ft, fields = STRUCTS[s]
        return f"{s} {{ {', '.join(self.lit(ft) for _ in fields)} }}"

    def leaf(self, ctx, t, exact):
        r = self.r
        cands = []   # ((text, kind, is an array), weight)
        for v in ctx.visible():
            if v.type == t:
                # Captured values are uniform; the body's own vary.
                uniform = v.name.startswith("k_") or v.name.startswith("un")
                cands.append(((v.name, "exact", False), 1.2 if uniform else 3))
            elif not exact and v.type in NUMS and implicit(v.type, t):
                cands.append(((v.name, "widen", False), 1))
            elif v.type == "i64" and v.name == "i" and is_int(t):
                cands.append(((f"(i as! {t})", "exact", False), 1.5))
        for v in ctx.visible():
            if v.type.startswith("arr:") and v.type.split(":")[1] == t:
                cands.append(((f"{v.name}[{self.array_index(ctx, v)}]", "exact", False), 2.5))
        if ctx.mode == "kernel" and "bitcast" in self.f and t in ("u32", "u64"):
            ft = "f32" if t == "u32" else "f64"
            for a, et in self.inputs:
                if et == ft:
                    cands.append(((f"bits_of_{ft}({a}[i])", "exact", False), 1))
        if ctx.mode == "kernel":
            arrays = [(a, et, 3) for a, et in self.inputs]
            arrays += [(o, et, 1) for o, et in self.outputs_readable()]
            arrays += [(s, et, 2) for s, et, _ in self.slices]
            arrays += [(tb, et, 1) for tb, et, _ in self.tables]
            for arr, et, w in arrays:
                if et == t:
                    cands.append(((arr, "exact", True), w))
                elif not exact and et in NUMS and implicit(et, t):
                    cands.append(((arr, "widen", True), 1))
        if not exact:
            cands.append(((None, "lit", False), 2))
        if not cands:
            return self.fallback(ctx, t), "exact"
        text, kind, is_array = self.pick(cands)
        if kind == "lit":
            return self.lit(t), "lit"
        return (self.read(ctx, text) if is_array else text), kind

    def fallback(self, ctx, t):
        """An exact expression of type t where no variable has that type,
        which happens only in a helper: a local the helper declares first,
        converted from a parameter."""
        if ctx.mode not in ("helper", "refhelper", "multi"):
            return self.lit(t)
        if t not in ctx.locals_of_type:
            p = self.r.choice(ctx.params)
            init = p.name if implicit(p.type, t) else f"({p.name} as! {t})"
            ctx.locals_of_type[t] = (f"q_{t}", f"let q_{t}: {t} = {init};")
        return ctx.locals_of_type[t][0]

    def outputs_readable(self):
        return [(o, et) for o, et in self.outputs if not (self.elem and self.elem[2] == o)]

    def read(self, ctx, arr):
        """A read of a captured array, slice or table, at an index chosen by
        the program's features and margins."""
        r = self.r
        if any(arr == tb for tb, _, _ in self.tables):
            return f"{arr}[{self.gather_index(ctx, arr)}]"
        if arr[0] == "o" or arr[0] == "s":
            return f"{arr}[i]"
        et = dict(self.inputs)[arr]
        opts = [("i", 5)]
        if "offset" in self.f and self.margin_hi > 0:
            opts.append(("hi", 3))
        if "offset" in self.f and self.margin_lo > 0:
            opts.append(("lo", 3))
        if "guarded" in self.f:
            opts.append(("guard", 1.5))
        if "gather" in self.f:
            opts.append(("gather", 1.5))
        if self.abort == "one" and not self.abort_placed:
            opts.append(("abort1", 0.6))
        if self.abort == "many" and "gather" in self.f:
            opts.append(("abortn", 0.4))
        k = self.pick(opts)
        if k == "hi":
            return f"{arr}[i + {r.randint(1, self.margin_hi)}]"
        if k == "lo":
            return f"{arr}[i - {r.randint(1, self.margin_lo)}]"
        if k == "guard":
            fill = self.slit(et) if et in STRUCTS else self.lit(et)
            if r.random() < 0.5:
                c = self.margin_hi + r.randint(1, 3)
                return f"(if i + {c} < {arr}.len {{ {arr}[i + {c}] }} else {{ {fill} }})"
            c = self.margin_lo + r.randint(1, 3)
            return f"(if i >= {c} {{ {arr}[i - {c}] }} else {{ {fill} }})"
        if k == "gather":
            return f"{arr}[{self.gather_index(ctx, arr)}]"
        if k == "abort1":
            self.abort_placed += 1
            return self.abort1_read(arr)
        if k == "abortn":
            self.abort_placed += 1
            e, _ = self.expr(ctx, "i64", 1, exact=True)
            return f"{arr}[({e} & 31)]"
        return f"{arr}[i]"

    def abort1_read(self, arr):
        if self.r.random() < 0.5:
            return f"{arr}[i + {self.margin_hi + 1}]"
        return f"{arr}[i - {self.margin_lo + 1}]"

    def gather_index(self, ctx, arr):
        gt = self.r.choice(self.ints)
        e, _ = self.expr(ctx, gt, 1, exact=True)
        if gt == "u64":
            e = f"({e} as! i64)"
        return f"({e} % {arr}.len)"

    def cond(self, ctx, d=None):
        b = self.bexpr(ctx, self.r.randint(1, 2) if d is None else d)
        if b.startswith("(") and self.balanced_outer(b):
            b = b[1:-1]
        return b

    @staticmethod
    def balanced_outer(s):
        depth = 0
        for k, ch in enumerate(s):
            depth += ch == "("
            depth -= ch == ")"
            if depth == 0 and k != len(s) - 1:
                return False
        return True

    def bexpr(self, ctx, d):
        r = self.r
        opts = [("cmp", 6)]
        bools = [v for v in ctx.visible() if v.type == "bool"]
        if ctx.mode == "kernel":
            bools_arr = [a for a, et in self.inputs + self.outputs_readable() if et == "bool"]
        else:
            bools_arr = []
        if bools or bools_arr:
            opts.append(("var", 2))
        if "logic" in self.f and d > 0:
            opts += [("and", 2), ("or", 2), ("not", 0.7)]
        if self.floats:
            opts.append(("nan", 0.4))
        if "structeq" in self.f and self.structs and d > 0:
            opts.append(("seq", 0.6))
        k = self.pick(opts)
        if k == "seq":
            s = r.choice(self.structs)
            # In parentheses: a condition does not start with a struct literal.
            return f"(({self.sexpr(ctx, s, d - 1)}) {r.choice(['==', '!='])} ({self.sexpr(ctx, s, d - 1)}))"
        if k == "var":
            if bools_arr and (not bools or r.random() < 0.4):
                return self.read(ctx, r.choice(bools_arr))
            return r.choice(bools).name
        if k == "and" or k == "or":
            return f"({self.bexpr(ctx, d - 1)} {'&&' if k == 'and' else '||'} {self.bexpr(ctx, d - 1)})"
        if k == "not":
            return f"(!{self.bexpr(ctx, d - 1)})"
        if k == "nan":
            a, _ = self.expr(ctx, r.choice(self.floats), max(0, d - 1), exact=True)
            return f"({a} != {a})"
        u = r.choice(self.types)
        op = r.choice(["<", "<=", ">", ">=", "==", "!="])
        a, ka = self.expr(ctx, u, max(0, d - 1))
        if ka == "lit":
            a = self.lit(u, cmp=True)
        if ka == "exact" and r.random() < 0.35:
            b = self.lit(u, cmp=True)
        else:
            b, _ = self.expr(ctx, u, max(0, d - 1), exact=ka != "exact")
        return f"({a} {op} {b})"

    def sexpr(self, ctx, s, d):
        r = self.r
        ft, fields = STRUCTS[s]
        vs = [v for v in ctx.visible() if v.type == s]
        opts = [("ctor", 2)]
        if vs:
            opts.append(("var", 3))
        sa = []
        if "aos" in self.f and ctx.mode == "kernel":
            sa = [a for a, et in self.inputs + self.outputs_readable() if et == s]
            if sa:
                opts.append(("elem", 3))
        if d > 0:
            opts += [("bin", 2), ("scale", 1.5), ("neg", 0.4)]
            if "ifvalue" in self.f:
                opts.append(("ifval", 0.5))
        k = self.pick(opts)
        if k == "var":
            return r.choice(vs).name
        if k == "elem":
            return self.read(ctx, r.choice(sa))
        if k == "ctor":
            return f"{s} {{ {', '.join(self.expr(ctx, ft, max(0, d - 1))[0] for _ in fields)} }}"
        if k == "bin":
            return f"({self.sexpr(ctx, s, d - 1)} {r.choice(['+', '-', '*'])} {self.sexpr(ctx, s, d - 1)})"
        if k == "scale":
            a = self.sexpr(ctx, s, d - 1)
            k2, _ = self.expr(ctx, ft, d - 1)
            form = r.randint(0, 2)
            if form == 2 and is_int(ft):
                return f"({a} / {self.divisor(ctx, ft, d - 1)})"
            return f"({a} * {k2})" if form == 0 else f"({k2} * {a})" if form == 1 else f"({a} / {k2})"
        if k == "neg":
            return f"(-{self.sexpr(ctx, s, d - 1)})"
        return f"(if {self.cond(ctx, d - 1)} {{ {self.sexpr(ctx, s, d - 1)} }} else {{ {self.sexpr(ctx, s, d - 1)} }})"

    # --- statements ----------------------------------------------------------

    def edepth(self):
        return self.r.choice([0, 1, 1, 2, 2, 3])

    def decl_type(self):
        ts = list(self.types)
        if "bool" in self.f:
            ts.append("bool")
        ts += self.structs
        return self.r.choice(ts)

    def block(self, ctx, n):
        out = []
        ctx.push()
        for _ in range(n):
            lines, ends = self.stmt(ctx)
            out += lines
            if ends:
                break
        ctx.pop()
        return out

    def sub(self, ctx, n, is_if):
        """A nested block: an if's branch or a loop's body."""
        ctx.depth += 1
        if is_if:
            ctx.ifdepth += 1
        lines = self.block(ctx, n)
        ctx.depth -= 1
        if is_if:
            ctx.ifdepth -= 1
        return ["    " + l for l in lines]

    def loop_body(self, ctx, head_lines, n):
        saved = ctx.ifdepth
        ctx.loops += 1
        ctx.ifdepth = 0
        ctx.depth += 1
        ctx.push()
        for v in head_lines[1]:
            ctx.add(v)
        lines = list(head_lines[0])
        for _ in range(n):
            ls, ends = self.stmt(ctx)
            lines += ls
            if ends:
                break
        ctx.pop()
        ctx.depth -= 1
        ctx.loops -= 1
        ctx.ifdepth = saved
        return ["    " + l for l in lines]

    def stmt(self, ctx):
        f = self.f
        self.budget -= 1
        nest = ctx.depth < self.maxdepth and self.budget > 0
        opts = [("decl", 4)]
        if ctx.mutables():
            opts += [("assign", 3), ("compound", 2.5)]
        if ctx.mode == "kernel":
            opts.append(("write", 3))
        if self.reds and ctx.mode == "kernel":
            opts.append(("reduce", 4))
        if "array" in f and ctx.mode == "kernel":
            opts.append(("arrdecl", 0.8))
            if any(v.type.startswith("arr:") for v in ctx.visible()):
                opts.append(("arrwrite", 2.5))
        if "ref" in f and ctx.mode in ("kernel", "refhelper") and self.ref_targets(ctx):
            opts.append(("refcall", 2))
        if "results" in f and ctx.mode == "kernel" and self.multihelpers:
            opts.append(("results", 1))
        if nest:
            if "match" in f and ctx.mode == "kernel" and self.ints:
                opts.append(("match", 0.8))
            if "if" in f:
                opts.append(("if", 3.5))
            if "while" in f:
                opts.append(("while", 1.5))
            if "for" in f:
                opts.append(("for", 1.5))
            if "loop" in f:
                opts.append(("loop", 1))
        if "break" in f and ctx.loops > 0:
            opts.append(("brkif", 1))
            if ctx.ifdepth > 0:
                opts.append(("brk", 1.5))
        if "continue" in f and ctx.mode == "kernel" and ctx.loops == 0:
            opts.append(("contif", 0.6))
            if ctx.ifdepth > 0:
                opts.append(("cont", 0.8))
        if ctx.mode in ("helper", "refhelper"):
            opts.append(("retif", 1))
            if ctx.ifdepth > 0 or ctx.loops > 0:
                opts.append(("ret", 1))
        kind = self.pick(opts)
        return getattr(self, "s_" + kind)(ctx)

    def s_arrdecl(self, ctx):
        r = self.r
        t = r.choice(self.types + (["bool"] if "bool" in self.f else []))
        n = r.choice([2, 4, 4, 8])
        name = self.name("r")
        if n <= 4 and r.random() < 0.5:
            init = f"[{', '.join(self.expr(ctx, t, 1, exact=True)[0] for _ in range(n))}]"
        else:
            init = f"[{self.expr(ctx, t, self.edepth(), exact=True)[0]}; {n}]"
        ctx.add(Var(name, f"arr:{t}:{n}", False))
        return [f"var {name}: {t}[{n}] = {init};"], False

    def s_arrwrite(self, ctx):
        v = self.r.choice([v for v in ctx.visible() if v.type.startswith("arr:")])
        t = v.type.split(":")[1]
        target = f"{v.name}[{self.array_index(ctx, v)}]"
        if self.r.random() < 0.4:
            return [self.compound(ctx, target, t)], False
        return [f"{target} = {self.expr(ctx, t, self.edepth())[0]};"], False

    def ref_targets(self, ctx):
        """(text, type) of what a reference parameter can be bound to here."""
        ts = {h[1] for h in self.refhelpers}
        out = []
        for v in ctx.mutables():
            if v.type in ts:
                out.append((v.name, v.type))
            elif v.type in STRUCTS and STRUCTS[v.type][0] in ts:
                out += [(f"{v.name}.{fld}", STRUCTS[v.type][0]) for fld in STRUCTS[v.type][1]]
        for v in ctx.visible():
            if v.type.startswith("arr:") and v.type.split(":")[1] in ts:
                out.append((f"{v.name}[{self.r.randint(0, int(v.type.split(':')[2]) - 1)}]", v.type.split(":")[1]))
        return out

    def s_refcall(self, ctx):
        target, t = self.r.choice(self.ref_targets(ctx))
        name, _, qt = self.r.choice([h for h in self.refhelpers if h[1] == t])
        return [f"{name}({target}, {self.expr(ctx, qt, self.edepth())[0]});"], False

    def s_results(self, ctx):
        name, params, rets = self.r.choice(self.multihelpers)
        a, b = self.name("v"), self.name("v")
        args = [self.expr(ctx, p, self.edepth())[0] for p in params]
        ctx.add(Var(a, rets[0], False))
        ctx.add(Var(b, rets[1], False))
        return [f"let {a}, {b} = {name}({', '.join(args)});"], False

    def s_match(self, ctx):
        r = self.r
        t = r.choice(self.ints)
        e, _ = self.expr(ctx, t, self.edepth(), exact=True)
        lines = [f"match {e} & 3 {{", "    0 => {"] + ["    " + l for l in self.sub(ctx, r.randint(1, 2), True)]
        lines += ["    },", f"    {r.choice(['1', '1, 2'])} => {{"]
        lines += ["    " + l for l in self.sub(ctx, r.randint(1, 2), True)]
        lines += ["    },", "    _ => {"] + ["    " + l for l in self.sub(ctx, r.randint(1, 2), True)]
        return lines + ["    },", "}"], False

    def s_decl(self, ctx):
        t = self.decl_type()
        mut = self.r.random() < 0.6
        name = self.name("v")
        e, _ = self.expr(ctx, t, self.edepth())
        ctx.add(Var(name, t, mut))
        return [f"{'var' if mut else 'let'} {name}: {t} = {e};"], False

    def s_assign(self, ctx):
        v = self.r.choice(ctx.mutables())
        if v.type in STRUCTS and self.r.random() < 0.5:
            ft, fields = STRUCTS[v.type]
            return [f"{v.name}.{self.r.choice(fields)} = {self.expr(ctx, ft, self.edepth())[0]};"], False
        return [f"{v.name} = {self.expr(ctx, v.type, self.edepth())[0]};"], False

    def compound(self, ctx, target, t):
        r = self.r
        if t == "bool":
            op = r.choice(["&&", "||"]) if "logic" in self.f else "=="
            return f"{target} = ({target} {op} {self.bexpr(ctx, 1)});"
        if t in STRUCTS:
            ft = STRUCTS[t][0]
            if r.random() < 0.5:
                return f"{target} {r.choice(['+=', '-='])} {self.sexpr(ctx, t, 1)};"
            if is_int(ft):
                return f"{target} *= {self.expr(ctx, ft, 1)[0]};"
            return f"{target} {r.choice(['*=', '/='])} {self.expr(ctx, ft, 1)[0]};"
        if is_int(t):
            opts = [("+=", 3), ("-=", 2), ("*=", 1), ("++", 1.5), ("--", 1)]
            if "bits" in self.f:
                opts += [("&=", 1), ("|=", 1), ("^=", 1)]
            if "shift" in self.f:
                opts += [("<<=", 0.6), (">>=", 0.6)]
            if "div" in self.f:
                opts += [("/=", 0.5), ("%=", 0.5)]
            op = self.pick(opts)
            if op in ("++", "--"):
                return f"{target}{op};"
            if op in ("<<=", ">>="):
                c, _ = self.expr(ctx, r.choice(self.ints), 1, exact=True)
                return f"{target} {op} {c};"
            if op in ("/=", "%="):
                return f"{target} {op} {self.divisor(ctx, t, 1)};"
            return f"{target} {op} {self.expr(ctx, t, self.edepth())[0]};"
        op = r.choice(["+=", "-=", "*=", "/="])
        return f"{target} {op} {self.expr(ctx, t, self.edepth())[0]};"

    def s_compound(self, ctx):
        v = self.r.choice(ctx.mutables())
        return [self.compound(ctx, v.name, v.type)], False

    def s_write(self, ctx):
        o, t = self.r.choice(self.outputs)
        target = self.elem[0] if self.elem and self.elem[2] == o else f"{o}[i]"
        if self.r.random() < 0.3 and t != "bool":
            return [self.compound(ctx, target, t)], False
        return [f"{target} = {self.expr(ctx, t, self.edepth())[0]};"], False

    def draw_reductions(self):
        """The loop's reductions: each has its operator for good."""
        r = self.rr
        for _ in range(r.choice([1, 1, 2, 3])):
            t = r.choice(self.types)
            ops = ["+=", "+=", "-=", "*=", "min", "max"]
            if is_int(t):
                ops += ["++", "--"] + (["&=", "|=", "^="] if "bits" in self.f else [])
            op = r.choice(ops)
            init = r.choice(["0", "1", "7"] if is_int(t) else ["0.0", "1.0", "-0.0", "2.5"])
            self.reds.append((self.name("r"), t, op, init))

    def draw_steady(self):
        """Reductions whose every iteration tells in the result: their values
        are small and differ from one iteration to the next. What the others
        accumulate is soon a NaN, a zero or the type's largest number."""
        r = self.rr
        for _ in range(r.randint(1, 2)):
            t = r.choice(self.types)
            small = is_int(t) and BITS[t] < 32
            op = r.choice(["+", "+", "-", "*"] + (["^"] if is_int(t) else []) + ([] if small else ["min", "max"]))
            e = f"((i * {r.choice([5, 37, 91])} + {r.randint(0, 127)}) & 127)"
            if op == "max":
                e = f"(i + {e})" if is_int(t) else f"(i * 0.5 + {e} * 0.1)"
            elif op == "min":
                e = f"(100000 - i - {e})" if is_int(t) else f"({e} * 0.1 - i * 0.5)"
            elif op == "*":
                e = f"({e} | 1)" if is_int(t) else f"(0.9 + {e} * 0.0016)"
            elif is_float(t):
                e = f"({e} * 0.1)"
            if t != "i64" and is_int(t):
                e = f"({e} as! {t})"
            init = {"min": "100000", "max": "0", "*": "1"}.get(op, "3")
            self.steady.append((self.name("q"), t, op if op in ("min", "max") else op + "=", init, e))

    def add_steady(self, body):
        r = self.rr
        for v, _, op, _, e in self.steady:
            lines = []
            if r.random() < 0.25:
                # The number of a marked loop of its own, which has a rule of
                # its own for where it runs in lanes.
                w = self.name("w")
                lines = [f"var {w} = 0;",
                         f"simd for k in {r.choice([5, 16, 19, 40])} {{ if (k & 3) != 1 {{ {w} += k + (i & 7); }} }}"]
                e = e.replace("(i * ", f"({w} + i * ", 1)
            line = f"{v} = {op}({v}, {e});" if op in ("min", "max") else f"{v} {op} {e};"
            if r.random() < 0.4:
                line = f"if (i & 3) != {r.randint(0, 3)} {{ {line} }}"
            k = self.insert_at(body, r)
            body[k:k] = lines + [line]

    def s_reduce(self, ctx):
        return [self.accumulate(ctx, self.r.choice(self.reds))], False

    def accumulate(self, ctx, red):
        v, t, op, _ = red
        if op in ("++", "--"):
            return f"{v}{op};"
        if op in ("min", "max"):
            return f"{v} = {op}({v}, {self.generic_arg(ctx, t, self.edepth())});"
        return f"{v} {op} {self.expr(ctx, t, self.edepth())[0]};"

    def s_if(self, ctx):
        r = self.r
        lines = [f"if {self.cond(ctx)} {{"] + self.sub(ctx, r.randint(1, 3), True)
        for _ in range(r.choice([0, 0, 0, 1, 1, 2])):
            lines += [f"}} else if {self.cond(ctx)} {{"] + self.sub(ctx, r.randint(1, 3), True)
        if r.random() < 0.5:
            lines += ["} else {"] + self.sub(ctx, r.randint(1, 3), True)
        return lines + ["}"], False

    def bound(self, ctx, bt, mask):
        if self.r.random() < 0.4:
            return str(self.r.randint(0, mask))
        e, _ = self.expr(ctx, bt, self.r.randint(0, 2), exact=True)
        return f"({e} & {mask})"

    def s_while(self, ctx):
        if "narrow" in self.f and self.r.random() < 0.5:
            return self.s_while64(ctx)
        c = self.name("c")
        cond = f"{c} < {self.bound(ctx, 'i32', 7)}"
        if self.r.random() < 0.7:
            cond += f" && {self.bexpr(ctx, self.r.randint(1, 2))}"
        body = self.loop_body(ctx, ([f"{c}++;"], [Var(c, "i32", False)]), self.r.randint(1, 4))
        ctx.add(Var(c, "i32", False))
        return [f"var {c}: i32 = 0;", f"while {cond} {{"] + body + ["}"], False

    def s_while64(self, ctx):
        """A 64-bit counter under a guard: a literal bound, a masked one, or
        one the caller passes, known only at run time and at times past 32
        bits (the second clause then ends the loop)."""
        r = self.r
        c = self.name("c")
        ct = r.choice(["i64", "i64", "u64"] if "u64" in self.types else ["i64"])
        big = [v.name for v in ctx.visible() if v.type == ct and v.name.startswith("un")]
        k = r.random()
        if big and k < 0.45:
            cond = f"{c} < {r.choice(big)} && {c} < {r.randint(1, 7)}"
        elif k < 0.7:
            cond = f"{c} < {r.randint(0, 7)}"
        else:
            cond = f"{c} < {self.bound(ctx, ct, 7)}"
        if r.random() < 0.6:
            cond += f" && {self.bexpr(ctx, r.randint(1, 2))}"
        step = r.choice([f"{c} += 1;", f"{c}++;", f"{c} += 2;"])
        body = self.loop_body(ctx, ([step], [Var(c, ct, False)]), r.randint(1, 4))
        ctx.add(Var(c, ct, False))
        start = r.choice(["0", "0", "1"])
        return [f"var {c}: {ct} = {start};", f"while {cond} {{"] + body + ["}"], False

    def s_for(self, ctx):
        j = self.name("j")
        bt = self.r.choice(["i64", "i64", "i32"])
        hi = self.bound(ctx, bt, 7)
        typed = hi.startswith("(")
        if self.r.random() < 0.4:
            lo = self.bound(ctx, bt, 3) if self.r.random() < 0.5 else str(self.r.randint(0, 2))
            typed = typed or lo.startswith("(")
            head = f"for {j} in {lo}..{hi} {{"
        else:
            head = f"for {j} in {hi} {{"
        # The counter has the bounds' type; literal bounds alone make it an i64.
        body = self.loop_body(ctx, ([], [Var(j, bt if typed else "i64", False)]), self.r.randint(1, 4))
        return [head] + body + ["}"], False

    def s_loop(self, ctx):
        c = self.name("c")
        head = [f"{c}++;", f"if {c} > {self.bound(ctx, 'i32', 7)} {{ break; }}"]
        body = self.loop_body(ctx, (head, [Var(c, "i32", False)]), self.r.randint(1, 4))
        tail = []
        if self.r.random() < 0.5:
            tail = [f"    if {self.cond(ctx)} {{ break; }}"]
        ctx.add(Var(c, "i32", False))
        return [f"var {c}: i32 = 0;", "loop {"] + body + tail + ["}"], False

    def s_brkif(self, ctx):
        return [f"if {self.cond(ctx)} {{ {self.r.choice(['break', 'continue'])}; }}"], False

    def s_brk(self, ctx):
        return [f"{self.r.choice(['break', 'continue'])};"], True

    def s_contif(self, ctx):
        return [f"if {self.cond(ctx)} {{ continue; }}"], False

    def s_cont(self, ctx):
        return ["continue;"], True

    def s_retif(self, ctx):
        if ctx.ret is None:
            return [f"if {self.cond(ctx)} {{ return; }}"], False
        return [f"if {self.cond(ctx)} {{ return {self.expr(ctx, ctx.ret, self.edepth())[0]}; }}"], False

    def s_ret(self, ctx):
        if ctx.ret is None:
            return ["return;"], True
        return [f"return {self.expr(ctx, ctx.ret, self.edepth())[0]};"], True

    # --- the program ---------------------------------------------------------

    def helper(self):
        r = self.r
        name = self.name("h")
        params = [(self.name("p"), r.choice(self.types)) for _ in range(r.randint(1, 3))]
        ret = r.choice(self.types)
        ctx = Ctx("helper", ret)
        for p, t in params:
            ctx.add(Var(p, t, False))
        ctx.params = list(ctx.visible())
        self.budget = r.randint(2, 7)
        body = []
        for _ in range(r.randint(1, 4)):
            body += self.stmt(ctx)[0]
        tail = f"return {self.expr(ctx, ret, self.edepth())[0]};"
        lines = [f"fn {name}({', '.join(f'{p}: {t}' for p, t in params)}) -> {ret} {{"]
        lines += ["    " + decl for _, decl in ctx.locals_of_type.values()]
        lines += ["    " + l for l in body] + ["    " + tail, "}"]
        self.helpers.append((name, [t for _, t in params], ret))
        return lines

    def ref_helper(self):
        """fn hr(p: T&, q: U): reads and writes p, some of it under
        conditions, and may hand p on to an earlier such helper."""
        r = self.r
        name = self.name("hr")
        t, qt = r.choice(self.types), r.choice(self.types)
        p, q = self.name("p"), self.name("p")
        ctx = Ctx("refhelper", None)
        ctx.add(Var(p, t, True))
        ctx.add(Var(q, qt, False))
        ctx.params = list(ctx.visible())
        self.refnames = {p}
        self.budget = r.randint(2, 6)
        body = []
        for _ in range(r.randint(1, 3)):
            lines, ends = self.stmt(ctx)
            body += lines
            if ends:
                break
        else:
            body.append(self.compound(ctx, p, t) if r.random() < 0.5
                        else f"{p} = {self.expr(ctx, t, self.edepth())[0]};")
        self.refnames = set()
        lines = [f"fn {name}({p}: {t}&, {q}: {qt}) {{"]
        lines += ["    " + decl for _, decl in ctx.locals_of_type.values()]
        lines += ["    " + l for l in body] + ["}"]
        self.refhelpers.append((name, t, qt))
        return lines

    def multi_helper(self):
        r = self.r
        name = self.name("hm")
        params = [(self.name("p"), r.choice(self.types)) for _ in range(r.randint(1, 2))]
        rets = [r.choice(self.types), r.choice(self.types)]
        ctx = Ctx("multi", None)
        for p, t in params:
            ctx.add(Var(p, t, False))
        ctx.params = list(ctx.visible())
        self.budget = 2
        body = []
        for _ in range(r.randint(0, 2)):
            body += self.s_decl(ctx)[0]
        vals = ", ".join(self.expr(ctx, t, self.edepth())[0] for t in rets)
        lines = [f"fn {name}({', '.join(f'{p}: {t}' for p, t in params)}) -> {rets[0]}, {rets[1]} {{"]
        lines += ["    " + decl for _, decl in ctx.locals_of_type.values()]
        lines += ["    " + l for l in body] + [f"    return {vals};", "}"]
        self.multihelpers.append((name, [t for _, t in params], rets))
        return lines

    def element_types(self):
        ts = list(self.types)
        if "bool" in self.f:
            ts.append("bool")
        if "aos" in self.f:
            ts += self.structs
        return ts

    def program(self):
        r = self.r
        f = self.f
        if "abort1" in f and r.random() < 0.12:
            self.abort = "one"
        elif "abortn" in f and ("gather" in f or "div" in f) and r.random() < 0.08:
            self.abort = "many"
        ets = self.element_types()
        for _ in range(r.randint(1, 4)):
            self.inputs.append((self.name("a"), r.choice(ets)))
        for _ in range(r.randint(1, 3)):
            self.outputs.append((self.name("o"), r.choice(ets)))
        for _ in range(r.randint(0, 3)):
            self.uniforms.append((self.name("un"), r.choice(self.types)))
        form = r.choice([x for x in FORMS if x in f])
        if form == "count" and "offset" in f:
            self.margin_hi = r.randint(0, 3)
        if form == "range":
            if "offset" in f:
                self.margin_hi = r.randint(0, 3)
                self.margin_lo = r.randint(0, 3)
            else:
                self.margin_lo = r.randint(0, 2)
        slice_src = {}
        if "offset" in f and self.margin_hi > 0:
            for _ in range(r.randint(0, 2)):
                a, et = r.choice(self.inputs)
                s = self.name("s")
                self.slices.append((s, et, r.randint(1, self.margin_hi)))
                slice_src[s] = a
        if "gather" in f and r.random() < 0.5:
            et = r.choice(self.types)
            self.tables.append((self.name("t"), et, r.choice([3, 4, 8, 5])))

        pure = "pure " if "bitcast" in f else ""
        out = [f"// spmd_fuzz seed={self.seed} abort={self.abort} form={form}",
               "import std;", "import math;", "",
               f'extern {pure}fn f32_of_bits(bits: u32) -> f32 = "gs_f32_from_bits";',
               f'extern {pure}fn f64_of_bits(bits: u64) -> f64 = "gs_f64_from_bits";',
               f'extern {pure}fn bits_of_f32(v: f32) -> u32 = "gs_f32_to_bits";',
               f'extern {pure}fn bits_of_f64(v: f64) -> u64 = "gs_f64_to_bits";', ""]
        for s in self.structs:
            ft, fields = STRUCTS[s]
            out.append(f"struct {s} {{ {', '.join(f'{x}: {ft}' for x in fields)} }}")
        if self.structs:
            out.append("")
        if "narrow" in f:
            tr = random.Random(self.seed * 7919 + 5)
            near = 2147483640
            out += [f"const KTA: i64[16] = [{', '.join(str(tr.randint(-5, 20)) for _ in range(16))}];",
                    f"const KTB: i64[8] = [{', '.join(str(near + tr.randint(0, 15)) for _ in range(8))}];",
                    f"const KTC: i32[8] = [{', '.join(str(tr.randint(0, 7)) for _ in range(8))}];",
                    f"const KTD: i64[8] = [{', '.join(str(tr.choice(EDGE32 + [0, 1, -1, 5])) for _ in range(8))}];",
                    f"const KTU: u64[8] = [{', '.join(str(tr.choice([0, 3, 255, 4294967295, 4294967296, 2147483648, 70000])) for _ in range(8))}];",
                    ""]
        if "call" in f:
            for _ in range(r.randint(1, 3)):
                out += self.helper() + [""]
        if "ref" in f:
            for _ in range(r.randint(1, 2)):
                out += self.ref_helper() + [""]
        if "results" in f and r.random() < 0.5:
            out += self.multi_helper() + [""]

        # The kernel. Its slices and tables, and one captured `let` of every
        # type, are uniform values the body reads.
        params = [f"{a}: {et}[:]" for a, et in self.inputs]
        params += [f"{o}: distinct {et}[:]" for o, et in self.outputs]
        params += [f"{u}: {t}" for u, t in self.uniforms]
        kern = [f"fn kernel({', '.join(params)}) {{", f"    let n = {self.outputs[0][0]}.len;"]
        if r.random() < 0.5:
            conds = [f"{a}.len == n" for a, _ in self.inputs + self.outputs[1:]]
            if conds:
                kern.append(f"    assert({' && '.join(conds)});")
        kctx = Ctx("kernel")
        for u, t in self.uniforms:
            kctx.add(Var(u, t, False))
        for t in sorted(set(self.types) | {"i32", "i64"}, key=NUMS.index):
            k = f"k_{t}"
            us = [u for u, ut in self.uniforms if ut == t]
            init = r.choice(us) if us and r.random() < 0.6 else self.lit(t)
            kern.append(f"    let {k}: {t} = {init};")
            kctx.add(Var(k, t, False))
        for s, et, c in self.slices:
            a = slice_src[s]
            kern.append(f"    let {s} = {a}[min({c}, {a}.len)..];")
        for tb, et, ln in self.tables:
            vals = ", ".join(self.lit(et) for _ in range(ln))
            kern.append(f"    let {tb}: {et}[{ln}] = [{vals}];")

        if self.reduce:
            if not self.short:
                self.draw_reductions()
            self.draw_steady()
        for v, t, op, init in self.reds + [q[:4] for q in self.steady]:
            kern.append(f"    {'reduce var' if is_float(t) else 'var'} {v}: {t} = {init};")
        if form == "count":
            head = f"simd for i in n{f' - {self.margin_hi}' if self.margin_hi else ''} {{"
        elif form == "range":
            head = f"simd for i in {self.margin_lo}..n{f' - {self.margin_hi}' if self.margin_hi else ''} {{"
        elif form == "elemfor":
            o, et = r.choice(self.outputs)
            self.elem = ("x", et, o)
            head = f"simd for &x, i in {o} {{"
        else:
            a, et = r.choice(self.inputs)
            self.elem = ("x", et, a)
            head = f"simd for x, i in {a} {{"
        if self.par:
            head = "par " + head
        kctx.push()
        kctx.add(Var("i", "i64", False))
        if self.elem:
            kctx.add(Var("x", self.elem[1], form == "elemfor"))
        self.budget = 1 if self.short else r.randint(5, 28)
        body = []
        for _ in range(self.rr.randint(0, 1) if self.short else r.randint(2, 7)):
            lines, ends = self.stmt(kctx)
            body += lines
            if ends:
                break
        if self.abort == "one" and not self.abort_placed:
            a, et = r.choice(self.inputs)
            v = self.name("v")
            body.insert(self.insert_at(body), f"let {v}: {et} = {self.abort1_read(a)};")
            self.abort_placed += 1
        if self.abort == "many" and not self.abort_placed:
            v = self.name("v")
            if "gather" in f:
                a, et = r.choice(self.inputs)
                stmt = f"let {v}: {et} = {a}[((i * 7 + k_i64) & 63)];"
            else:
                stmt = f"let {v}: i64 = k_i64 / ((i * 7 + k_i64) & 7);"
            body.insert(self.insert_at(body), stmt)
            self.abort_placed += 1
        for red in self.reds:
            if not any(re.search(rf"\b{red[0]}\b", l) for l in body):
                body.insert(self.insert_at(body) if red[2] in ("++", "--") else len(body), self.accumulate(kctx, red))
        self.add_steady(body)
        # Every output is written at the end of an iteration that gets there.
        for o, t in [] if self.short else self.outputs:
            target = self.elem[0] if self.elem and self.elem[2] == o else f"{o}[i]"
            body.append(f"{target} = {self.expr(kctx, t, self.edepth())[0]};")
        kern += ["    " + head] + ["        " + l for l in body] + ["    }"]
        for v, t, _, _ in self.reds + [q[:4] for q in self.steady]:
            if is_int(t):
                kern.append(f'    print(n, " {v} ", {v});')
            else:
                # As a float output's hashes: the bits, and a NaN's as one.
                kern.append(f'    print(n, " {v} ", bits_of_{t}({v}), " ", '
                            f'if {v} != {v} {{ 1 }} else {{ bits_of_{t}({v}) }});')
        kern += ["}", ""]
        out += kern

        used = {et for _, et in self.inputs + self.outputs}
        used |= {STRUCTS[et][0] for et in used if et in STRUCTS}
        hashed = {et for _, et in self.outputs}
        hashed |= {STRUCTS[et][0] for et in hashed if et in STRUCTS}
        for t in sorted(used, key=lambda t: (t in STRUCTS, t == "bool", t)):
            out += (self.fill_struct(t) if t in STRUCTS else self.fill_fn(t)) + [""]
        for t in sorted(hashed, key=lambda t: (t in STRUCTS, t)):
            out += (self.hash_struct(t) if t in STRUCTS else self.hash_fn(t)) + [""]
        out += self.main_fn()
        return Program(self.seed, "\n".join(out) + "\n", self.abort, form)

    def insert_at(self, body, r=None):
        """Where a statement can go among the body's lines: anywhere but
        between a match and its arms."""
        k = (r or self.r).randint(0, len(body))
        while k > 0 and (body[k - 1].lstrip().startswith("match ") or body[k - 1].strip() == "},"):
            k -= 1
        return k

    def fill_fn(self, t):
        """Deterministic contents for an array of t from a seed: mostly small
        values, some random bit patterns, and with "edge" the type's corner
        values."""
        edge_rate = self.r.choice([3, 5, 9]) if "edge" in self.f else 0
        lines = [f"fn fill_{t}(xs: {t}[:], seed: u64) {{",
                 "    var s: u64 = seed * 2654435761 + 1;", "    for &x in xs {",
                 "        s = s * 6364136223846793005 + 1442695040888963407;",
                 "        let r = s >> 20;"]
        if t == "bool":
            return lines + ["        x = (r & 1) == 0;", "    }", "}"]
        if is_float(t):
            bits_t, of_bits = ("u32", "f32_of_bits") if t == "f32" else ("u64", "f64_of_bits")
            edges = EDGE_F32 if t == "f32" else EDGE_F64
            edge_vals = ", ".join(str(e) for e in edges)
            ordinary = "x = (((r >> 8) % 2001) as! i64 - 1000) * 0.125;"
            random_bits = f"x = {of_bits}({'s' if bits_t == 'u64' else 's as! u32'});"
        else:
            lo, hi = int_range(t)
            edges = sorted({0, 1, lo, hi, lo + 1, hi - 1} | ({-1, -2} if lo < 0 else {2}))
            if "narrow" in self.f and BITS[t] == 64:
                edges = sorted(set(edges) | {v for v in EDGE32 if lo <= v <= hi})
            edge_vals = ", ".join(lit_text(e) for e in edges)
            if signed(t):
                ordinary = f"x = (((r >> 8) % 41) as! {t}) - 20;"
            elif t == "u64":
                ordinary = "x = (r >> 8) % 41;"
            else:
                ordinary = f"x = ((r >> 8) % 41) as! {t};"
            random_bits = "x = s;" if t == "u64" else f"x = s as! {t};"
        lines.insert(1, f"    let edge: {'u32' if t == 'f32' else 'u64' if t == 'f64' else t}"
                        f"[{len(edges)}] = [{edge_vals}];")
        pick_edge = (f"x = {'f32_of_bits' if t == 'f32' else 'f64_of_bits'}(edge[((r >> 8) % {len(edges)}) as! i64]);"
                     if is_float(t) else f"x = edge[((r >> 8) % {len(edges)}) as! i64];")
        body = []
        if edge_rate:
            body += [f"        if r % {edge_rate} == 0 {{", "            " + pick_edge,
                     "        } else if r % 7 == 1 {"]
        else:
            body += ["        if r % 7 == 1 {"]
        body += ["            " + random_bits, "        } else {", "            " + ordinary, "        }"]
        return lines + body + ["    }", "}"]

    def fill_struct(self, s):
        """An array of structs from an array of its members' type, three or
        two to an element."""
        ft, fields = STRUCTS[s]
        k = len(fields)
        zero = "0.0" if is_float(ft) else "0"
        return [f"fn fill_{s}(xs: {s}[:], seed: u64) {{",
                f"    var ms: {ft}[>..] = [];", f"    ms.resize(xs.len * {k}, {zero});",
                f"    fill_{ft}(ms, seed);", "    for &x, i in xs {",
                f"        x = {s} {{ {', '.join(f'ms[i * {k} + {j}]' for j in range(k))} }};", "    }", "}"]

    def hash_struct(self, s):
        ft, fields = STRUCTS[s]
        k = len(fields)
        zero = "0.0" if is_float(ft) else "0"
        lines = [f"fn hash_{s}(xs: {s}[:], canon: bool) -> u64 {{",
                 f"    var ms: {ft}[>..] = [];", f"    ms.resize(xs.len * {k}, {zero});", "    for x, i in xs {"]
        lines += [f"        ms[i * {k} + {j}] = x.{fld};" for j, fld in enumerate(fields)]
        return lines + ["    }", f"    return hash_{ft}(ms, canon);", "}"]

    def hash_fn(self, t):
        lines = [f"fn hash_{t}(xs: {t}[:], canon: bool) -> u64 {{",
                 "    var h: u64 = 14695981039346656037;", "    for v in xs {"]
        if t == "bool":
            lines.append("        h = (h ^ (if v { 1 } else { 2 })) * 1099511628211;")
        elif t == "f32":
            lines.append("        let b: u32 = if canon && v != v { 2143289344 } else { bits_of_f32(v) };")
            lines.append("        h = (h ^ b) * 1099511628211;")
        elif t == "f64":
            lines.append("        let b: u64 = if canon && v != v { 9221120237041090560 } else { bits_of_f64(v) };")
            lines.append("        h = (h ^ b) * 1099511628211;")
        elif signed(t):
            lines.append("        h = (h ^ (v as! u64)) * 1099511628211;")
        else:
            lines.append("        h = (h ^ v) * 1099511628211;")
        return lines + ["    }", "    return h;", "}"]

    @staticmethod
    def zero_struct(s):
        ft, fields = STRUCTS[s]
        return f"{s} {{ {', '.join('0.0' if is_float(ft) else '0' for _ in fields)} }}"

    def uniform_arg(self, t):
        r = self.r
        k = r.random()
        if k < 0.45:
            return self.lit(t)
        if is_float(t):
            if k < 0.6 and "edge" in self.f:
                bits = r.choice(EDGE_F32 if t == "f32" else EDGE_F64)
                return f"{'f32_of_bits' if t == 'f32' else 'f64_of_bits'}({bits})"
            return f"n * {r.choice(['0.75', '1.5', '(-0.5)'])} - 2.0"
        if "narrow" in self.f and BITS[t] == 64 and k < 0.7:
            big = r.choice([v for v in EDGE32 if v > 0])
            if t == "u64":
                return r.choice([f"((n + {big}) as! u64)", f"(({big} - n) as! u64)", f"((n * {big}) as! u64)"])
            return r.choice([f"n + {big}", f"{big} - n", f"n * {big}", f"(-{big}) - n"])
        if t == "i64":
            return f"n * {r.randint(1, 5)} - {r.randint(0, 9)}"
        return f"(n * {r.randint(1, 5)} - {r.randint(0, 9)}) as! {t}"

    def main_fn(self):
        r = self.r
        lens = [0, 1, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 33, 64, r.randint(100, 400)]
        chosen = r.sample(lens, r.randint(3, 6))
        if self.reduce:
            # A lane an iteration up to 4096 (§11.3), a block an iteration up
            # to 256.
            chosen += self.rr.sample([255, 257, 300, 1000, 4095, 4096, 4097, 4200, 5000, 9001], 3)
        lines = ["fn main() {", "    var lens: i64[>..] = [];"]
        lines += [f"    lens.push({n});" for n in chosen]
        lines += ["    for n in lens {"]
        for k, (a, et) in enumerate(self.inputs + self.outputs):
            z = "false" if et == "bool" else self.zero_struct(et) if et in STRUCTS else "0"
            lines += [f"        var {a}: {et}[>..] = [];", f"        {a}.resize(n, {z});",
                      f"        fill_{et}({a}, {r.randint(1, 1 << 30)} + (n as! u64));"]
        args = [a for a, _ in self.inputs + self.outputs] + [self.uniform_arg(t) for _, t in self.uniforms]
        lines.append(f"        kernel({', '.join(args)});")
        for o, et in self.outputs:
            if is_float(et) or (et in STRUCTS and is_float(STRUCTS[et][0])):
                lines.append(f'        print(n, " {o} ", hash_{et}({o}, false), " ", hash_{et}({o}, true));')
            else:
                lines.append(f'        print(n, " {o} ", hash_{et}({o}, false));')
        return lines + ["    }", "}"]


def generate(seed, feats):
    return Gen(seed, feats).program()


# --- the oracle ----------------------------------------------------------------

class Config:
    def __init__(self, name, cc, defines, extra, opt=2):
        self.name, self.cc, self.defines, self.extra, self.opt = name, cc, defines, extra, opt
        self.spmd = "GS_SPMD=0" not in defines


# (suffix, flags in the msvc style, flags in the gcc style, defines). A
# function with a `simd for` has a version for each level above the one its
# C is built for, and picks one at run time; GS_SIMD caps the versions at a
# build's own level, so that it runs that level's lanes on any machine.
LEVELS = [("", [], [], ["GS_SIMD=0"]),
          ("-avx2", ["/arch:AVX2"], ["-mavx2", "-mfma"], ["GS_SIMD=1"]),
          ("-avx512", ["/arch:AVX512"], ["-mavx512f", "-mavx512bw", "-mavx512dq", "-mavx512vl", "-mfma"], [])]


def make_configs(ccs, names, intrin=False):
    """The reference first: the scalar loop alone (-DGS_SPMD=0) at the
    default level. The scalar loop at the other levels and unoptimized tell a
    mismatch of the C compiler's from one of the lowering's: a lowered build
    that disagrees with the reference where the scalar build at its level
    agrees is the lowering's. MSVC's and gcc's lowered builds are the lane
    layer's x86 intrinsics (runtime_lanes.h), clang's its vector extensions;
    with `intrin`, clang's and gcc's are built over the other as well
    (spmdx). The last lowered build of a compiler is the default one
    (spmd-versions), whose functions pick a version at run time."""
    configs = []
    for name in names:
        cc = ccs.get(name)
        if not cc:
            sys.exit(f"C compiler {name} not found (have {', '.join(ccs)})")
        pre = "" if name == names[0] else f"{name}-"
        levels = [(suffix, msvc if cc.style == "msvc" else gnu, cap) for suffix, msvc, gnu, cap in LEVELS]
        for suffix, extra, cap in levels:
            configs.append(Config(f"{pre}ref{suffix}", cc, ["GS_SPMD=0"] + cap, extra))
        for suffix, extra, cap in levels:
            configs.append(Config(f"{pre}spmd{suffix}", cc, cap, extra))
        configs.append(Config(f"{pre}spmd-versions", cc, [], []))
        # The lane layer a compiler does not default to: the intrinsics for
        # clang, the vector extensions for gcc on x86-64.
        other = {"clang": "1", "gcc": "0"}.get(cc.name)
        if intrin and other:
            for suffix, extra, cap in levels:
                configs.append(Config(f"{pre}spmdx{suffix}", cc, [f"GS_SPMD_INTRIN={other}"] + cap, extra))
    configs.append(Config("scalar-Od", configs[0].cc, ["GS_SPMD=0"], [], opt=0))
    return configs


# The pragma that lets clang's loop vectorizer at a `simd for` without
# proving the iterations independent. clang 22 miscompiles some bodies under
# it (test/spmd_fuzz_issues/README.md), so by default the fuzzer removes it
# from the C before building: what it tests is the compiler's own lowering.
VECTORIZE_PRAGMA = re.compile(r'_Pragma\("clang loop vectorize\(assume_safety\)"\)'
                              r'|#pragma clang loop vectorize\(assume_safety\)')
REPORT_LOWERED = re.compile(r"simd for: lowered, unit (\d+)")
REPORT_NOT = re.compile(r"simd for: not lowered: (.*)")


def normalize_message(line):
    line = re.sub(r"^.*?:\d+:(\d+:)? ", "", line.strip())
    line = re.sub(r"\b(un|[vacjhprsot])\d+\b", "#", line)
    line = re.sub(r"\b\d+\b", "N", line)
    return line[:140]


def normalize_reason(text):
    text = re.sub(r"\(?\b(line|at) \d+\)?", "", text)
    text = re.sub(r"[\w./\\-]+\.goose:\d+(:\d+)?", "<loc>", text)
    text = re.sub(r"\b(un|[vacjhprsot])\d+\b", "#", text)
    return text.strip()[:140]


class Outcome:
    """What happened to one program."""

    def __init__(self):
        self.status = None      # rejected, crash, cfail, ok, mismatch
        self.message = ""
        self.warnings = []
        self.reports = []       # ("lowered", unit) or ("not", reason)
        self.ref = None         # (code, out, err) of the reference
        self.mismatches = []    # (config, why)
        self.results = {}
        self.logs = {}
        self.aborted = False
        self.stripped = 0       # vectorizer pragmas removed from the C
        self.nan_diffs = []     # configurations differing only in NaN bits


def run_exe(exe, timeout, env=None):
    try:
        p = subprocess.run([str(exe)], capture_output=True, timeout=timeout, cwd=str(exe.parent), env=env)
        return p.returncode, tc.decode(p.stdout), tc.decode(p.stderr)
    except subprocess.TimeoutExpired:
        return "timeout", "", ""


# The sign and payload of a NaN that an operation computes are not something
# C compilers keep: LLVM, for one, may rewrite -(a + b) + b as b - (a + b),
# which is the same number but not the same NaN, at one optimization level
# and not another. A difference only there is counted apart from the
# mismatches unless --strict-nan.
NAN_BITS = "NaN bits differ"


def float_lines_only_nan(a, b):
    """Whether two outputs differ only in exact float hashes whose NaN-
    canonical twins agree: a NaN's sign or payload, and nothing else."""
    la, lb = a.split("\n"), b.split("\n")
    if len(la) != len(lb):
        return False
    for x, y in zip(la, lb):
        if x == y:
            continue
        px, py = x.split(), y.split()
        if len(px) != 4 or len(py) != 4 or px[:2] != py[:2] or px[3] != py[3]:
            return False
    return True


def compare(ref, got, abort):
    """Why `got` differs from the reference, or None."""
    rc, ro, re_ = ref
    gc, go, ge = got
    if rc == "timeout" or gc == "timeout":
        return None if rc == gc else f"timeout: reference {rc}, this {gc}"
    if abort == "many" and rc != 0:
        if gc != rc:
            return f"exit code {gc}, reference {rc}"
        if not ge:
            return "no abort message"
        if go != ro:
            return NAN_BITS if float_lines_only_nan(ro, go) else "stdout differs before the abort"
        return None
    if gc != rc:
        return f"exit code {gc}, reference {rc}"
    if go != ro:
        return NAN_BITS if float_lines_only_nan(ro, go) else "stdout differs"
    if ge != re_:
        return "stderr differs"
    return None


def check(args, configs, src, abort, work):
    """Compile src, build it under every configuration, run and compare."""
    o = Outcome()
    work.mkdir(parents=True, exist_ok=True)
    g = work / "p.goose"
    c = work / "p.c"
    tc.write_text(g, src)
    env = dict(os.environ, GOOSE_SPMD_REPORT="1")
    # A reduction's lanes run where they pay, by the C compiler and the level;
    # two programs in three run them everywhere.
    if len(src) % 3:
        env.setdefault("GOOSE_SPMD_SUMS", "1")
    try:
        p = subprocess.run([args.exe, "-O2", "--standalone", "-o", str(c), str(g)], env=env,
                           capture_output=True, timeout=300)
        gcode, gout, gerr = p.returncode, tc.decode(p.stdout), tc.decode(p.stderr)
    except subprocess.TimeoutExpired:
        gcode, gout, gerr = "timeout", "", ""
    o.logs["goose"] = f"exit {gcode}\n{gout}{gerr}"
    for line in gerr.splitlines():
        m = REPORT_LOWERED.search(line)
        if m:
            o.reports.append(("lowered", m.group(1)))
            continue
        m = REPORT_NOT.search(line)
        if m:
            o.reports.append(("not", normalize_reason(m.group(1))))
        elif ": warning: " in line:
            o.warnings.append(normalize_message(line.split(": warning: ", 1)[1]))
    if gcode != 0:
        errors = [l for l in gerr.splitlines() if ": error: " in l or "error:" in l]
        if gcode == 1 and errors and not re.search(r"internal error|Assertion failed", gerr):
            o.status = "rejected"
            o.message = normalize_message(errors[0].split("error: ", 1)[-1])
        else:
            o.status = "crash"
            o.message = f"goose exit {gcode}: " + (gerr.strip().splitlines() or ["(no output)"])[-1][:200]
        return o
    if args.pragma == "strip":
        text = c.read_text(encoding="utf-8")
        text, k = VECTORIZE_PRAGMA.subn("", text)
        o.stripped = k
        if k:
            tc.write_text(c, text)
    built = {}
    for cfg in configs:
        exe = work / f"{cfg.name}{tc.EXE_SUFFIX}"
        ok, log = cfg.cc.compile(c, exe, opt=cfg.opt, defines=cfg.defines, extra=cfg.extra, warn="none")
        o.logs[f"build-{cfg.name}"] = log
        if ok:
            built[cfg.name] = exe
    if len(built) != len(configs):
        o.status = "cfail"
        o.message = "C build failed: " + ", ".join(cfg.name for cfg in configs if cfg.name not in built)
        return o
    # A `par simd for` on few threads has chunks of several vectors; the
    # count is the program's own, from its text.
    runenv = None
    if "par simd for" in src:
        threads = ("", "2", "3", "7")[len(src) % 4]
        if threads:
            runenv = dict(os.environ, GOOSE_THREADS=threads)
    for cfg in configs:
        o.results[cfg.name] = run_exe(built[cfg.name], args.timeout, runenv)
    o.ref = o.results[configs[0].name]
    o.aborted = o.ref[0] != 0
    for cfg in configs[1:]:
        why = compare(o.ref, o.results[cfg.name], abort)
        if why == NAN_BITS and not args.strict_nan:
            o.nan_diffs.append(cfg.name)
        elif why:
            o.mismatches.append((cfg.name, why))
    o.status = "mismatch" if o.mismatches else "ok"
    return o


def mismatch_blame(o, configs):
    """"scalar" where a build of the scalar loop alone disagrees with the
    reference (the C compiler, or Goose's scalar code), "lowering" where only
    lowered builds do."""
    spmd = {c.name: c.spmd for c in configs}
    return "lowering" if all(spmd[n] for n, _ in o.mismatches) else "scalar"


def keep(dest, src, o, configs, note=""):
    dest.mkdir(parents=True, exist_ok=True)
    tc.write_text(dest / "p.goose", src)
    lines = [f"status: {o.status}", f"message: {o.message}", note]
    if o.status == "mismatch":
        lines.append(f"blame: {mismatch_blame(o, configs)}")
    for name, why in o.mismatches:
        lines.append(f"mismatch {name}: {why}")
    for name, (code, out, err) in o.results.items():
        tc.write_text(dest / f"{name}.out.txt", f"exit {code}\n--- stdout\n{out}\n--- stderr\n{err}\n")
    for name, log in o.logs.items():
        tc.write_text(dest / f"{name}.log.txt", log)
    tc.write_text(dest / "summary.txt", "\n".join(lines) + "\n")


def suppress_crash_dialogs():
    """A crashing program must exit, not wait on Windows Error Reporting."""
    if tc.IS_WINDOWS:
        import ctypes
        ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002)  # FAILCRITICALERRORS | NOGPFAULTERRORBOX


def fuzz(args, feats, configs):
    base = ROOT / "build" / "spmd_fuzz" / "work"
    base.mkdir(parents=True, exist_ok=True)
    keep_dir = Path(args.keep_failing).resolve() if args.keep_failing else None
    stats = Counter()
    rejects, warnings, reasons, units, forms_lowered = Counter(), Counter(), Counter(), Counter(), Counter()
    failures = []
    unexpected = []
    nan_seeds = []
    lock = threading.Lock()
    start = time.time()

    def one(seed):
        prog = generate(seed, feats)
        work = base / f"s{seed}"
        o = check(args, configs, prog.text, prog.abort, work)
        untagged_abort = o.status == "ok" and o.aborted and prog.abort == "none"
        if keep_dir and (o.status in ("mismatch", "cfail", "crash") or untagged_abort):
            dest = keep_dir / (f"untagged_aborts/s{seed}" if untagged_abort else f"s{seed}")
            keep(dest, prog.text, o, configs, f"abort tag: {prog.abort}")
            if (work / "p.c").exists():
                shutil.copy(work / "p.c", dest / "p.c")
        return seed, prog, o, work

    done = 0
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as ex:
        futs = [ex.submit(one, s) for s in range(args.seed, args.seed + args.count)]
        for fut in concurrent.futures.as_completed(futs):
            seed, prog, o, work = fut.result()
            with lock:
                done += 1
                stats[o.status] += 1
                if o.status == "rejected":
                    rejects[o.message] += 1
                else:
                    for w in o.warnings:
                        warnings[w] += 1
                if o.status in ("ok", "mismatch"):
                    stats[f"form:{prog.form}"] += 1
                    stats[f"abort:{prog.abort}"] += 1
                    if o.aborted:
                        stats[f"aborted:{prog.abort}"] += 1
                        if prog.abort == "none":
                            unexpected.append((seed, o.ref[2].strip()[:160]))
                    if not o.reports:
                        reasons["(no report line)"] += 1
                    for kind, val in o.reports:
                        if kind == "lowered":
                            units[val] += 1
                            forms_lowered[prog.form] += 1
                        else:
                            reasons[val] += 1
                if o.nan_diffs:
                    nan_seeds.append(seed)
                if o.status in ("mismatch", "crash", "cfail"):
                    failures.append((seed, o))
                    label = o.status.upper()
                    if o.status == "mismatch":
                        blame = mismatch_blame(o, configs)
                        stats[f"blame:{blame}"] += 1
                        label += f" ({blame})"
                    print(f"{label} seed {seed}: {o.message} "
                          f"{'; '.join(f'{n}: {w}' for n, w in o.mismatches)}", flush=True)
                if args.verbose:
                    print(f"seed {seed}: {o.status} {o.message}", flush=True)
                elif done % 50 == 0:
                    print(f"... {done}/{args.count} ({time.time() - start:.0f} s)", flush=True)
            if o.status in ("ok", "rejected") and not args.keep_work:
                shutil.rmtree(work, ignore_errors=True)

    took = time.time() - start
    n = args.count
    accepted = stats["ok"] + stats["mismatch"]
    print()
    print(f"spmd_fuzz: {n} programs (seeds {args.seed}..{args.seed + n - 1}), "
          f"configurations {', '.join(c.name for c in configs)}, {took:.0f} s with {args.jobs} jobs")
    print(f"  accepted {accepted} ({100.0 * accepted / max(1, n):.1f}%), rejected {stats['rejected']}, "
          f"compiler crashes {stats['crash']}, C build failures {stats['cfail']}")
    if rejects:
        print("  rejections:")
        for msg, k in rejects.most_common(25):
            print(f"    {k:5}  {msg}")
    if warnings and args.verbose:
        print("  warnings in accepted programs:")
        for msg, k in warnings.most_common(10):
            print(f"    {k:5}  {msg}")
    print("  loop forms: " + ", ".join(f"{f} {stats[f'form:{f}']}" for f in FORMS))
    print(f"  abort tags: none {stats['abort:none']} (aborted {stats['aborted:none']}), "
          f"one {stats['abort:one']} (aborted {stats['aborted:one']}), "
          f"many {stats['abort:many']} (aborted {stats['aborted:many']})")
    for seed, msg in unexpected[:10]:
        print(f"    untagged program aborted: seed {seed}: {msg}")
    lowered = sum(units.values())
    print(f"  lowering: {lowered} loops lowered"
          + (f" (units {', '.join(f'{u}: {k}' for u, k in sorted(units.items()))};"
             f" forms {', '.join(f'{f}: {k}' for f, k in forms_lowered.items())})" if lowered else ""))
    if reasons:
        print("  not lowered:")
        for msg, k in reasons.most_common(20):
            print(f"    {k:5}  {msg}")
    if nan_seeds:
        print(f"  differing only in NaN signs or payloads (not counted): {len(nan_seeds)} "
              f"(seeds {', '.join(map(str, sorted(nan_seeds)[:12]))})")
    print(f"  mismatches {stats['mismatch']}: of the lowering {stats['blame:lowering']}, "
          f"of the scalar builds {stats['blame:scalar']}")
    if failures and keep_dir:
        print(f"  kept under {keep_dir}")
    return 1 if failures else 0


# --- the reducer -------------------------------------------------------------------

def statement_units(lines):
    """Candidate edits of a program's lines: (description, new lines)."""
    cands = []
    for i, line in enumerate(lines):
        s = line.strip()
        if not s or s.startswith("//") or s.startswith("import") or s.startswith("extern"):
            continue
        if s.endswith("{") and not s.startswith("}"):
            depth, end, first_end = 0, None, None
            for j in range(i, len(lines)):
                before = depth
                depth += lines[j].count("{") - lines[j].count("}")
                if j > i and first_end is None and before == 1 and lines[j].strip().startswith("}"):
                    first_end = j
                if depth == 0:
                    end = j
                    break
            if end is None:
                continue
            cands.append(lines[:i] + lines[end + 1:])
            if first_end is not None and not s.startswith("fn ") and not s.startswith("struct"):
                # The construct replaced by its first block: an if by its
                # branch, a loop by one pass of its body.
                cands.append(lines[:i] + lines[i + 1:first_end] + lines[end + 1:])
        elif (s.endswith(";") and not s.startswith("return")) or \
                (s.endswith("}") and "{" in s and s.count("{") == s.count("}")):
            cands.append(lines[:i] + lines[i + 1:])
    return cands


BINOPS = [" && ", " || ", " == ", " != ", " <= ", " >= ", " < ", " > ", " << ", " >> ",
          " + ", " - ", " * ", " / ", " % ", " & ", " | ", " ^ ", " as! ", " as "]


def expression_edits(lines):
    cands = []
    for i, line in enumerate(lines):
        stack = []
        for k, ch in enumerate(line):
            if ch == "(":
                stack.append(k)
            elif ch == ")" and stack:
                a = stack.pop()
                inner = line[a + 1:k]
                for part in split_top(inner):
                    if part != inner:
                        cands.append(lines[:i] + [line[:a] + part + line[k + 1:]] + lines[i + 1:])
    return cands


def split_top(inner):
    """The operands of a binary expression or an if-value, at top level."""
    m = re.match(r"^if (.*) \{ (.*) \} else \{ (.*) \}$", inner)
    if m:
        return [m.group(2), m.group(3)]
    depth = 0
    for k in range(len(inner)):
        ch = inner[k]
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
        elif depth == 0:
            for op in BINOPS:
                if inner.startswith(op, k):
                    left, right = inner[:k], inner[k + len(op):]
                    if op.strip() in ("as", "as!"):
                        return [f"({left})"]
                    return [f"({left})", f"({right})"]
    return []


def check_files(args, configs):
    bad = 0
    for k, name in enumerate(args.check):
        path = Path(name).resolve()
        src = path.read_text(encoding="utf-8")
        m = re.search(r"abort=(\w+)", src)
        work = ROOT / "build" / "spmd_fuzz" / "check" / f"f{k}"
        shutil.rmtree(work, ignore_errors=True)
        o = check(args, configs, src, m.group(1) if m else "none", work)
        bad += o.status != "ok"
        blame = f" ({mismatch_blame(o, configs)})" if o.status == "mismatch" else ""
        print(f"{path}: {o.status}{blame} {o.message} "
              f"{'; '.join(f'{n}: {w}' for n, w in o.mismatches)}".rstrip())
        for kind, val in o.reports:
            print(f"    simd for: {'lowered, unit ' + val if kind == 'lowered' else 'not lowered: ' + val}")
        if o.nan_diffs:
            print(f"    NaN signs or payloads differ (not counted) in: {', '.join(o.nan_diffs)}")
        if o.status != "ok":
            keep(work, src, o, configs)
            print(f"    the builds and their output are under {work}")
    return 1 if bad else 0


def reduce(args, configs):
    """Greedy reduction of a failing program: delete statements and whole
    constructs, replace a construct by its first block, and replace a
    parenthesized expression by one of its operands, keeping each edit after
    which every mismatch the program started with persists (or, for a
    compiler crash or a failed C build, the same failure)."""
    path = Path(args.reduce).resolve()
    src = path.read_text(encoding="utf-8")
    m = re.search(r"abort=(\w+)", src)
    abort = m.group(1) if m else "none"
    work = ROOT / "build" / "spmd_fuzz" / "reduce"
    shutil.rmtree(work, ignore_errors=True)
    o = check(args, configs, src, abort, work / "base")
    if o.status not in ("mismatch", "crash", "cfail"):
        sys.exit(f"{path}: no mismatch to reduce ({o.status} {o.message})")
    want = set(o.mismatches)
    status = o.status
    print(f"reducing {path}: {status} {o.message} {o.mismatches}")
    counter = [0]
    clock = threading.Lock()

    def interesting(lines):
        with clock:
            counter[0] += 1
            k = counter[0]
        text = "\n".join(lines) + "\n"
        r = check(args, configs, text, abort, work / f"c{k}")
        shutil.rmtree(work / f"c{k}", ignore_errors=True)
        if r.status != status:
            return False
        if status == "mismatch":
            return want <= set(r.mismatches)
        return r.message.split(":")[0] == o.message.split(":")[0]

    lines = src.rstrip("\n").split("\n")
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as ex:
        changed = True
        while changed:
            changed = False
            for gen in (statement_units, expression_edits):
                k = 0
                while True:
                    cands = gen(lines)
                    if k >= len(cands):
                        break
                    batch = cands[k:k + args.jobs]
                    hits = list(ex.map(interesting, batch))
                    if any(hits):
                        lines = batch[hits.index(True)]
                        changed = True
                        print(f"  {len(lines)} lines", flush=True)
                        k += hits.index(True)
                    else:
                        k += len(batch)
    out = path.with_name(path.stem + ".reduced.goose")
    tc.write_text(out, "\n".join(lines) + "\n")
    final = check(args, configs, "\n".join(lines) + "\n", abort, work / "final")
    keep(work / "final", "\n".join(lines) + "\n", final, configs)
    print(f"wrote {out} ({len(lines)} lines); its builds' output is under {work / 'final'}")
    return 0


def main():
    tc.setup_console()
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", help="the goose compiler under test (default: build/Release)")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--count", type=int, default=200)
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 2))
    ap.add_argument("--features", default="all")
    ap.add_argument("--cc", default="clang", help="comma-separated C compilers (clang, v145, gcc); "
                    "the first one's GS_SPMD=0 build is the reference")
    ap.add_argument("--intrin", action="store_true",
                    help="also build clang's and gcc's lowered loops over the lane layer each does "
                         "not default to (spmdx): clang's over the x86 intrinsics, gcc's over the "
                         "vector extensions")
    ap.add_argument("--pragma", choices=["strip", "keep"], default="strip",
                    help="remove clang's vectorize(assume_safety) from the C before building "
                         "(default), or build the C as emitted")
    ap.add_argument("--strict-nan", action="store_true",
                    help="count outputs that differ only in NaN signs or payloads as mismatches")
    ap.add_argument("--timeout", type=float, default=30.0, help="seconds per run of a program")
    ap.add_argument("--keep-failing", metavar="DIR")
    ap.add_argument("--keep-work", action="store_true", help="keep every program's work directory")
    ap.add_argument("--print", type=int, metavar="SEED", help="print one generated program and exit")
    ap.add_argument("--reduce", metavar="FILE", help="reduce a failing program")
    ap.add_argument("--check", metavar="FILE", nargs="+",
                    help="run the oracle on saved programs (their abort tag read from the first line)")
    ap.add_argument("--verbose", "-v", action="store_true")
    args = ap.parse_args()
    feats = parse_features(args.features)
    if args.print is not None:
        sys.stdout.write(generate(args.print, feats).text)
        return 0
    args.exe = str(tc.find_goose(args.exe))
    suppress_crash_dialogs()
    configs = make_configs(tc.find_ccs(), [c.strip() for c in args.cc.split(",") if c.strip()],
                           args.intrin)
    if args.reduce:
        return reduce(args, configs)
    if args.check:
        return check_files(args, configs)
    return fuzz(args, feats, configs)


if __name__ == "__main__":
    raise SystemExit(main())
