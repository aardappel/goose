#!/usr/bin/env python3
"""run_reductions.py: loops that sum, count, or take a minimum (spec §11.3),
as a `simd for` lowered to lanes against the same loop left to the C
compiler's vectorizer. What it measures decides which of them run in lanes
(Spmd::When in src/codegen_spmd.h); REDUCTIONS.md has the numbers.

    python bench/spmd/run_reductions.py                    # MSVC and clang on Windows
    python bench/spmd/run_reductions.py --wsl              # gcc and clang in WSL
    python bench/spmd/run_reductions.py --everywhere       # lanes also where the rule has none

Each kernel is one loop over arrays of `--sizes` elements, all in cache at the
default. It is built with the lanes off and on (GOOSE_SPMD, or -DGS_SPMD in
WSL) at each of `--levels`, the versions of a function capped at it, and the
programs run in turn on one CPU (`--cpu`), `--rounds` times, the best kept. A
cell is nanoseconds per element with the lanes off, with them on, and the
first over the second; a line whose results are not all equal ends in DIFF,
and the script then exits with 1.
"""

import argparse
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
WORK = ROOT / "build" / "spmd-reductions"

# Name, element type, the variables, the body over `x`, `i`, `ys`, `zs`, a
# table and `k` (500), the result.
INTS = [
    ("sum_i32_i64", "i32", "var t = 0;",
     "t += x;", "t"),
    ("sum_i32_i32", "i32", "var t: i32 = 0;",
     "t += x;", "t as i64"),
    ("sum_i64", "i64", "var t = 0;",
     "t += x;", "t"),
    ("dot_i32", "i32", "var t: i32 = 0;",
     "t += x * ys[i];", "t as i64"),
    ("dot_i32_i64", "i32", "var t = 0;",
     "t += (x as i64) * ys[i];", "t"),
    ("minmax_i32", "i32", "var lo: i32 = 1 << 30; var hi: i32 = 0;",
     "lo = min(lo, x); hi = max(hi, x);", "(hi - lo) as i64"),
    ("min_i64", "i64", "var lo = 1 << 60;",
     "lo = min(lo, x);", "lo"),
    ("condsum_i32", "i32", "var t: i32 = 0;",
     "if x > k { t += x; }", "t as i64"),
    ("condsum_i64", "i32", "var t = 0;",
     "if x > k { t += x; }", "t"),
    ("count_i32", "i32", "var n = 0;",
     "if x > k { n++; }", "n"),
    ("count2_i32", "i32", "var n = 0;",
     "if x > k && ys[i] < k { n++; }", "n"),
    ("sum_u8", "u8", "var t = 0;",
     "t += x;", "t"),
    ("count_u8", "u8", "var n = 0;",
     "if x > 77 { n++; }", "n"),
    ("sad_u8", "u8", "var t = 0;",
     "t += abs(x as i32 - ys[i] as i32);", "t"),
    ("xorhash", "u32", "var h: u32 = 0;",
     "h ^= x * 2654435761;", "h as i64"),
    ("or_u32", "u32", "var h: u32 = 0;",
     "h |= x;", "h as i64"),
    ("prod_u32", "u32", "var h: u32 = 1;",
     "h *= x | 1;", "h as i64"),
    ("ifelse", "i32", "var t: i32 = 0;",
     "let y = ys[i]; if x > k { if y > k { t += x; } else { t += y * 3; } } else { t += x ^ y; }", "t as i64"),
    ("ifmem", "i32", "var t: i32 = 0;",
     "if x > k { t += ys[i] * 3; if ys[i] > k { t += zs[i]; } }", "t as i64"),
    ("cmp_f32", "f32", "var n = 0;",
     "if x * x + ys[i] * ys[i] < 5000.0 { n++; }", "n"),
    ("table", "i32", "var t: i32 = 0;",
     "t += tab[x & 255];", "t as i64"),
    ("div_i32", "i32", "var t: i32 = 0;",
     "t += x / (ys[i] | 1);", "t as i64"),
    ("collatz", "i32", "var t = 0;",
     "var n = x + 1; var c: i32 = 0; while n != 1 && c < 60 { n = if (n & 1) == 0 { n >> 1 } else { (n * 3 + 1) & 0xFFFFFF }; c++; } t += c;", "t"),
    ("bits", "u32", "var t = 0;",
     "var v = x; var c: i32 = 0; while v != 0 { v &= v - 1; c++; } t += c;", "t"),
    ("inner8", "i32", "var t: i32 = 0;",
     "var a = x; for j in 8 { a = a * 31 + ys[i]; } t += a;", "t as i64"),
    ("mandel", "f32", "var t = 0;",
     "let cr = x * 0.01; let ci = ys[i] * 0.01; var r = cr; var m = ci; var c: i32 = 0; while c < 40 { let r2 = r * r; let m2 = m * m; if r2 + m2 > 4.0 { break; } m = 2.0 * r * m + ci; r = r2 - m2 + cr; c++; } t += c;", "t"),
    ("sqrt_count", "f32", "var n: i32 = 0;",
     "let s = sqrt(x); if s * 3.0 > ys[i] { n += 2; } else { n += 1; }", "n as i64"),
]
FLOATS = [
    ("fsum", "f32", "reduce var t: f32 = 0.0;",
     "t += x;", "t"),
    ("fdot", "f32", "reduce var t: f32 = 0.0;",
     "t += x * ys[i];", "t"),
    ("fsum64", "f64", "reduce var t = 0.0;",
     "t += x;", "t"),
    ("fdot32_64", "f32", "reduce var t = 0.0;",
     "t += (x as f64) * ys[i];", "t"),
    ("fminmax", "f32", "reduce var lo: f32 = 1000000.0; reduce var hi: f32 = 0.0;",
     "lo = min(lo, x); hi = max(hi, x);", "hi - lo"),
    ("fcond", "f32", "reduce var t: f32 = 0.0;",
     "if x > 500.0 { t += x; }", "t"),
    ("fcount", "f32", "reduce var t: f32 = 0.0; var n = 0;",
     "if x > 500.0 { t += x; n++; }", "t + n as f32"),
    ("fdist", "f32", "reduce var t: f32 = 0.0;",
     "let d = x - ys[i]; t += d * d;", "t"),
    ("fifelse", "f32", "reduce var t: f32 = 0.0;",
     "let y = ys[i]; if x > 500.0 { if y > 500.0 { t += x * y; } else { t += y; } } else { t += x * 3.0; }", "t"),
    ("fsqrt", "f32", "reduce var t: f32 = 0.0;",
     "t += sqrt(x * x + ys[i]);", "t"),
    ("fpoly", "f32", "reduce var t: f32 = 0.0;",
     "let a = x * 0.001; t += ((((a * 0.1 + 0.2) * a + 0.3) * a + 0.4) * a + 0.5) * a;", "t"),
    ("fwhile", "f32", "reduce var t: f32 = 0.0;",
     "var a = x; while a > 1.0 { a = a * 0.5 - 0.1; } t += a;", "t"),
    ("ftable", "i32", "reduce var t: f32 = 0.0;",
     "t += ftab[x & 255];", "t"),
    ("fifmem", "f32", "reduce var t: f32 = 0.0;",
     "if x > 500.0 { t += ys[i] * 3.0; if ys[i] > 500.0 { t += zs[i]; } }", "t"),
]

LEVELS = {"sse2": ["-DGS_SIMD=0"], "avx2": ["-mavx2", "-mfma", "-DGS_SIMD=1"],
          "avx512": ["-mavx512f", "-mavx512bw", "-mavx512dq", "-mavx512vl", "-mfma"]}
SLOW = {"collatz", "bits", "mandel", "fwhile", "inner8"}


def program(kernels, flt, sizes):
    def result_type(name):
        if name in ("fsum64", "fdot32_64"):
            return "f64"
        return "f32" if flt else "i64"

    zero = "0.0" if flt else "0"
    o = "import std;\nimport math;\nimport os;\n\n"
    for name, t, decls, body, result in kernels:
        o += (f"fn {name}(xs: const {t}[:], ys: const {t}[:], zs: const {t}[:], tab: const i32[256]&, "
              f"ftab: const f32[256]&, k: i32) -> {result_type(name)} {{\n"
              f"    if xs.len != ys.len || xs.len != zs.len {{ return {zero}; }}\n"
              f"    {decls}\n    simd for x, i in xs {{ {body} }}\n    return {result};\n}}\n")
    o += """
fn time<T, Body>(name: string, n: i64, reps: i64) {
    var best = 1.0e9;
    var last: T = 0;
    for r in 9 {
        let s = clock();
        for q in reps { let v = Body(q); if v == 1234567 { print("!"); } last = v; }
        let e = clock() - s;
        if e < best { best = e; }
    }
    print(name, " ", n, " ", best * 1.0e9 / (reps * n) as f64, " ", last);
}

fn main() {
    var tab: i32[256] = [0; 256];
    var ftab: f32[256] = [0.0; 256];
    for i in 256 { tab[i] = (i * 37 % 101) as! i32; ftab[i] = (i * 37 % 101) as f32; }
"""
    if flt:
        o = o.replace("last: T = 0;", "last: T = 0.0;").replace("v == 1234567 ", "v == 1234567.0 ")
    for t in ("i32", "u8", "u32", "i64", "f32", "f64"):
        for v, a, c in (("x", 7919, 3), ("y", 104729, 5), ("z", 1299709, 7)):
            e = f"(i * {a} / {c}) % {250 if t == 'u8' else 1000}"
            cast = "" if t == "i64" else f" as{'' if t[0] == 'f' else '!'} {t}"
            o += (f"    var {v}_{t}: {t}[>..] = [];\n"
                  f"    for i in {max(sizes)} {{ {v}_{t}.push({f'({e})' if cast else e}{cast}); }}\n")
    o += f"    for n in {sizes} {{\n        let reps = max(1, 2000000 / n);\n"
    for name, t, *_ in kernels:
        # An element changes from call to call, so that no call is hoisted.
        o += (f"        time<{result_type(name)}>(\"{name}\", n, max(1, reps / {20 if name in SLOW else 1})) {{ q => "
              f"x_{t}[q % n] = x_{t}[(q + 1) % n]; {name}(x_{t}[..n], y_{t}[..n], z_{t}[..n], tab, ftab, 500) }};\n")
    return o + "    }\n}\n"


def run(cmd, **kw):
    p = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, **kw)
    if p.returncode:
        sys.exit(f"{' '.join(map(str, cmd))}\n{(p.stdout + p.stderr)[-2000:]}")
    return p.stdout


def pinned(exe, cpu):
    if os.name != "nt":
        return run(["taskset", "-c", cpu, exe])
    import ctypes
    p = subprocess.Popen([str(exe)], stdout=subprocess.PIPE, text=True)
    pin = ctypes.windll.kernel32.SetProcessAffinityMask
    pin.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
    ok = pin(int(p._handle), 1 << cpu)
    stdout, _ = p.communicate()
    if p.returncode:
        sys.exit(f"{exe} exited with {p.returncode}")
    if not ok:
        sys.exit(f"could not pin {exe} to CPU {cpu}")
    return stdout


def table(cells, build, args):
    """Builds every cell's program lanes off and on, and prints their times."""
    keys = [(*c, on) for c in cells for on in (0, 1)]
    with ThreadPoolExecutor(args.jobs) as ex:
        exes = dict(zip(keys, ex.map(build, keys)))
    res = {}
    for _ in range(args.rounds):
        for k in keys:
            for line in pinned(exes[k], args.cpu).splitlines():
                name, n, ns, value = line.split(" ")
                best, values = res.setdefault((name, int(n)), ({}, set()))
                best[k] = min(best.get(k, 1e9), float(ns))
                values.add(value)
    print("%-12s %6s" % ("ns/elem", "n") + "".join("%21s" % f"{cc} {lv}" for cc, lv in cells))
    differ = False
    for (name, n), (best, values) in res.items():
        line = "%-12s %6d" % (name, n)
        for c in cells:
            off, on = best[(*c, 0)], best[(*c, 1)]
            line += "  %6.3f %6.3f %4.1fx" % (off, on, off / on)
        same = len(values) == 1
        differ |= not same
        print(line + ("" if same else "  DIFF"), flush=True)
    return differ


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", default=str(ROOT / "build" / "Release" / "goose.exe"))
    ap.add_argument("--wsl", action="store_true", help="gcc and clang in WSL instead of the C compilers here")
    ap.add_argument("--cc", help="default clang,msvc, or gcc,clang in WSL")
    ap.add_argument("--levels", default="sse2,avx2,avx512")
    ap.add_argument("--sizes", default="1000,16384")
    ap.add_argument("--kernels", help="only these (default all of them)")
    ap.add_argument("--everywhere", action="store_true",
                    help="run every loop in lanes under every compiler and level (GOOSE_SPMD_SUMS=1)")
    ap.add_argument("--cpu", type=int, default=8)
    ap.add_argument("--rounds", type=int, default=2)
    ap.add_argument("--jobs", type=int, default=6, help="programs built at once; they run one at a time")
    ap.add_argument("--linux", action="store_true", help=argparse.SUPPRESS)
    args = ap.parse_args()
    ccs = (args.cc or ("gcc,clang" if args.wsl or args.linux else "clang,msvc")).split(",")
    cells = [(cc, lv) for cc in ccs for lv in args.levels.split(",")]
    only = args.kernels.split(",") if args.kernels else None
    env = dict(os.environ, GOOSE_SPMD_SUMS="1") if args.everywhere else dict(os.environ)
    differ = False
    for group, kernels, flt in (("ints", INTS, False), ("floats", FLOATS, True)):
        kernels = [k for k in kernels if not only or k[0] in only]
        if not kernels:
            continue
        src = WORK / f"{group}.goose"
        if args.linux:
            def build(key):
                cc, lv, on = key
                exe = Path.home() / "goose-spmd-reductions" / f"{group}-{cc}-{lv}-{on}"
                exe.parent.mkdir(exist_ok=True)
                run([cc, "-O2", *LEVELS[lv], f"-DGS_SPMD={on}", src.with_suffix(".c"), "-o", exe,
                     "-lm", "-pthread", "-ldl"])
                return exe
            differ |= table(cells, build, args)
            continue
        WORK.mkdir(parents=True, exist_ok=True)
        src.write_text(program(kernels, flt, [int(n) for n in args.sizes.split(",")]), encoding="utf-8")
        if args.wsl:
            run([args.exe, "-O2", "--standalone", "-o", src.with_suffix(".c"), src], env=env)
            continue

        def build(key):
            cc, lv, on = key
            d = WORK / f"{group}-{cc}-{lv}-{on}"
            d.mkdir(exist_ok=True)
            shutil.copy(src, d / "p.goose")
            run([args.exe, "build", "--cc", {"clang": "clang-cl"}.get(cc, cc), "--simd", lv, "p.goose", "-o",
                 "p.exe"], cwd=d, env=dict(env, GOOSE_SPMD=str(on)))
            return d / "p.exe"
        differ |= table(cells, build, args)
    if args.wsl:
        script = Path(__file__).resolve()
        at = f"/mnt/{script.drive[0].lower()}{script.as_posix()[2:]}"
        return subprocess.run(["wsl.exe", "-e", "python3", at, "--linux", "--cc", ",".join(ccs), "--levels", args.levels,
                               "--cpu", str(args.cpu), "--rounds", str(args.rounds), "--jobs", str(args.jobs)]
                              + (["--kernels", args.kernels] if only else [])).returncode
    return 1 if differ else 0


if __name__ == "__main__":
    raise SystemExit(main())
