#!/usr/bin/env python3
"""run_spmd.py: the `simd for` kernels of bench/spmd/kernels, side by side
with ISPC.

For each kernel <name>.goose it builds and runs
  (a) Goose scalar: the same source with every `simd for` made a `for`, a
      generated copy under the build directory;
  (b) Goose `simd for`, as the compiler under test lowers it;
both under each C build (MSVC /O2 at its default level, /arch:AVX2 and
/arch:AVX512, and clang /O2 at the same three, with the lane layer's vector
extensions and again with its x86 intrinsics, MSVC's), and
  (c) ISPC's code for <name>.ispc at sse2-i32x4, avx2-i32x8 and
      avx512skx-x16, linked with the clang-built driver <name>_main.c, shown
      on the MSVC and clang rows of the same instruction-set level.
Every program prints `time_ms <best of reps>` and `checksum <hex>`, and runs
`--rounds` times, one program at a time and the rounds interleaved; the best
is kept. The table gives milliseconds and the speedup over Goose scalar of
the same C build, and flags each checksum that differs from that build's
Goose scalar.

The Goose compiler runs with GOOSE_SPMD_REPORT=1; the `simd for: ...` lines
it prints on stderr are listed under each kernel.

Options:
  --exe <goose.exe>   the compiler under test (default: this tree's build)
  --kernels a,b       only these kernels
  --reps N            timed repetitions inside each program (default 15)
  --rounds N          runs of each program, interleaved (default 2)
  --cpu N             pin every run to this CPU
  --cc name           only C builds of this compiler: v145 or clang
  --ispc <ispc.exe>   (default C:/stuff/ispc-v1.32.0-windows/bin/ispc.exe)
  --no-ispc           leave ISPC out
  --out <dir>         build directory (default build/spmd under the repo)
  --jobs N            parallel builds (default 4); runs are always one at a time
  --vec-report        run nothing: say, per `simd for` loop of today's C and
                      per C build, whether the C compiler vectorizes it
                      (clang's -Rpass remarks, MSVC's /Qvec-report:2)

Timings are only as good as the machine is idle: run it alone.
"""
import argparse
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

here = Path(__file__).resolve().parent
repo = here.parents[1]
sys.path.insert(0, str(repo / "scripts"))
import toolchain as tc  # noqa: E402

KDIR = here / "kernels"
KERNELS = ["mandelbrot", "mandelbrot_i64", "mandelbrot_bound", "branchy", "stencil", "aobench",
           "volume", "options", "noise", "particles", "rayhit"]

# (label, C compiler, flags, ISPC target shown on that row)
# The `simd for` column under MSVC is the lane layer's x86 intrinsics
# (runtime_lanes.h); the clang rows marked "intrin" build it there too
# (GS_SPMD_INTRIN), beside clang's own rows of its vector extensions.
#
# A row is one instruction set. A function with a `simd for` would otherwise
# pick the widest version the CPU has at run time, so each row below the
# widest caps the versions at its own level (GS_SIMD), which is what
# `goose build --simd sse2` and `--simd avx2` do.
BASE, AVX2 = ["/DGS_SIMD=0"], ["/arch:AVX2", "/DGS_SIMD=1"]
BUILDS = [
    ("MSVC /O2", "v145", BASE, "sse2-i32x4"),
    ("MSVC /O2 /arch:AVX2", "v145", AVX2, "avx2-i32x8"),
    ("MSVC /O2 /arch:AVX512", "v145", ["/arch:AVX512"], "avx512skx-x16"),
    ("clang /O2", "clang", BASE, "sse2-i32x4"),
    ("clang /O2 /arch:AVX2", "clang", AVX2, "avx2-i32x8"),
    ("clang /O2 /arch:AVX512", "clang", ["/arch:AVX512"], "avx512skx-x16"),
    ("clang /O2 intrin", "clang", BASE + ["/DGS_SPMD_INTRIN=1"], None),
    ("clang /O2 /arch:AVX2 intrin", "clang", AVX2 + ["/DGS_SPMD_INTRIN=1"], None),
    ("clang /O2 /arch:AVX512 intrin", "clang", ["/arch:AVX512", "/DGS_SPMD_INTRIN=1"], None),
]
ISPC_TARGETS = ["sse2-i32x4", "avx2-i32x8", "avx512skx-x16"]
STACK_RESERVE = "GS_STACK_RESERVE=2147483648ull"
DEFAULT_ISPC = Path("C:/stuff/ispc-v1.32.0-windows/bin/ispc" + tc.EXE_SUFFIX)


def slug(s):
    return re.sub(r"[^A-Za-z0-9]+", "_", s).strip("_").lower()


def scalar_source(text):
    """The kernel with every `simd for` a plain `for`."""
    return re.sub(r"\bsimd(\s+for\b)", r"\1", text)


def goose_to_c(exe, src, cfile, log):
    env = dict(os.environ, GOOSE_SPMD_REPORT="1")
    r = subprocess.run([str(exe), "-O2", "--standalone", "-o", str(cfile), str(src)],
                       capture_output=True, text=True, errors="replace", env=env)
    text = (r.stdout or "") + (r.stderr or "")
    tc.write_text(log, text)
    return r.returncode == 0, text


def run_exe(exe, reps):
    try:
        r = subprocess.run([str(exe), str(reps)], capture_output=True, text=True,
                           errors="replace", timeout=900)
    except subprocess.TimeoutExpired:
        return None, None, "timeout"
    t = re.search(r"^time_ms\s+([0-9.eE+-]+)", r.stdout, re.M)
    c = re.search(r"^checksum\s+([0-9a-fA-F]+)", r.stdout, re.M)
    if r.returncode != 0 or not t or not c:
        return None, None, f"exit {r.returncode}: {(r.stdout + r.stderr).strip()[:300]}"
    return float(t.group(1)), c.group(1).lower(), None


def pin(cpu):
    """Keep this process, and the programs it starts from here on, on one CPU."""
    if sys.platform == "win32":
        import ctypes
        k32 = ctypes.windll.kernel32
        k32.GetCurrentProcess.restype = ctypes.c_void_p
        k32.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
        k32.SetProcessAffinityMask(k32.GetCurrentProcess(), 1 << cpu)
    else:
        os.sched_setaffinity(0, {cpu})


def simd_loop_lines(cfile):
    """The C line of each loop the compiler marked GS_SIMD_LOOP: the line
    after the marker."""
    lines = Path(cfile).read_text(encoding="utf-8", errors="replace").splitlines()
    return [n + 2 for n, l in enumerate(lines) if l.strip() == "GS_SIMD_LOOP"]


def vec_report(exe, ccs, builds, kernels, out):
    """For each kernel's `simd for` loops as today's C carries them, whether
    each C build vectorizes the loop: clang's -Rpass remarks and MSVC's
    /Qvec-report:2, at the loop's line. Compiles only; runs nothing."""
    vdir = out / "vecreport"
    vdir.mkdir(parents=True, exist_ok=True)
    print("| kernel | loop (C line) | " + " | ".join(b[0] for b in builds) + " |")
    print("|---|---|" + "---|" * len(builds))
    for k in kernels:
        cfile = vdir / f"{k}_simd.c"
        ok, text = goose_to_c(exe, KDIR / f"{k}.goose", cfile, vdir / f"{k}.goose.log")
        if not ok:
            print(f"| {k} | goose failed |" + " |" * len(builds))
            continue
        loops = simd_loop_lines(cfile)
        verdicts = {n: [] for n in loops}
        for label, ccname, flags, _ in builds:
            cc = ccs[ccname]
            if ccname == "clang":
                extra = flags + ["/clang:-Rpass=loop-vectorize", "/clang:-Rpass-missed=loop-vectorize",
                                 "/clang:-Rpass-analysis=loop-vectorize"]
            else:
                extra = flags + ["/Qvec-report:2"]
            obj = vdir / f"{k}_{slug(label)}.obj"
            _, log = cc.compile_object(cfile, obj, opt=2, defines=[STACK_RESERVE], extra=extra)
            tc.write_text(vdir / f"{k}_{slug(label)}.log", log)
            for n in loops:
                if ccname == "clang":
                    # clang-cl writes its locations MSVC's way, file(line,col).
                    hits = [l for l in log.splitlines()
                            if re.search(rf"(\.c:{n}:\d+:|\({n},\d+\):) remark", l)]
                    vec = [l for l in hits if "vectorized loop" in l]
                    if vec:
                        m = re.search(r"vectorization width: (\d+)", vec[0])
                        verdicts[n].append(f"vectorized, width {m.group(1)}" if m else "vectorized")
                    else:
                        why = [re.sub(r"^.*remark: ", "", l).split(" [-R")[0] for l in hits]
                        verdicts[n].append("scalar" + (f": {why[-1]}" if why else " (no remark)"))
                else:
                    hits = [l for l in log.splitlines() if re.search(rf"\({n}\) : info C500", l)]
                    if any("C5001" in l for l in hits):
                        verdicts[n].append("vectorized")
                    else:
                        m = re.search(r"reason '(\d+)'", " ".join(hits))
                        verdicts[n].append(f"scalar (reason {m.group(1)})" if m else "scalar")
        for n in loops:
            print(f"| {k} | {n} | " + " | ".join(verdicts[n]) + " |")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe")
    ap.add_argument("--kernels")
    ap.add_argument("--reps", type=int, default=15)
    ap.add_argument("--rounds", type=int, default=2)
    ap.add_argument("--cpu", type=int)
    ap.add_argument("--cc")
    ap.add_argument("--ispc", default=str(DEFAULT_ISPC))
    ap.add_argument("--no-ispc", action="store_true")
    ap.add_argument("--out", default=str(repo / "build" / "spmd"))
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--vec-report", action="store_true")
    args = ap.parse_args()
    tc.setup_console()

    exe = tc.find_goose(args.exe)
    ccs = tc.find_ccs()
    kernels = args.kernels.split(",") if args.kernels else KERNELS
    builds = [b for b in BUILDS if b[1] in ccs and (not args.cc or b[1] == args.cc)]
    if args.vec_report:
        vec_report(exe, ccs, builds, kernels, Path(args.out))
        return
    ispc = None if args.no_ispc else Path(args.ispc)
    if ispc and not ispc.exists():
        print(f"no ispc at {ispc}; ISPC columns left out")
        ispc = None
    if ispc and "clang" not in ccs:
        print("no clang to build the ISPC drivers with; ISPC columns left out")
        ispc = None
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)

    # Build everything first, in parallel; then run one program at a time.
    jobs = []           # (kernel, column, build label or ispc target, thunk -> exe or error)
    reports = {}        # kernel -> `simd for:` lines from the compiler
    errors = {}         # (kernel, column, label) -> why there is no number
    for k in kernels:
        src = KDIR / f"{k}.goose"
        if not src.exists():
            print(f"no kernel {src}")
            continue
        kdir = out / k
        kdir.mkdir(parents=True, exist_ok=True)
        scalar = kdir / f"{k}_scalar.goose"
        tc.write_text(scalar, scalar_source(src.read_text(encoding="utf-8")))
        cfiles = {}
        for col, gsrc in (("scalar", scalar), ("simd", src)):
            cfile = kdir / f"{k}_{col}.c"
            ok, text = goose_to_c(exe, gsrc, cfile, kdir / f"{k}_{col}.goose.log")
            if col == "simd":
                reports[k] = [l.strip() for l in text.splitlines() if "simd for" in l]
            if ok:
                cfiles[col] = cfile
            else:
                for b in builds:
                    errors[(k, col, b[0])] = "goose failed: " + (text.strip().splitlines() or ["?"])[0]
        for label, ccname, flags, _ in builds:
            for col, cfile in cfiles.items():
                exe_path = kdir / f"{k}_{col}_{slug(label)}{tc.EXE_SUFFIX}"

                def build(cfile=cfile, exe_path=exe_path, ccname=ccname, flags=flags,
                          log=kdir / f"{k}_{col}_{slug(label)}.cc.log"):
                    exe_path.unlink(missing_ok=True)
                    ok, text = ccs[ccname].compile(cfile, exe_path, opt=2, defines=[STACK_RESERVE],
                                                   extra=flags, log=log)
                    return (exe_path, None) if ok and exe_path.exists() else (None, f"C build failed, see {log}")
                jobs.append((k, col, label, build))
        ispc_src = KDIR / f"{k}.ispc"
        driver = KDIR / f"{k}_main.c"
        if ispc and ispc_src.exists() and driver.exists():
            for target in ISPC_TARGETS:
                tdir = kdir / f"ispc_{target}"

                def build(k=k, target=target, tdir=tdir, ispc_src=ispc_src, driver=driver):
                    tdir.mkdir(parents=True, exist_ok=True)
                    obj = tdir / f"{k}_ispc.obj"
                    r = subprocess.run([str(ispc), str(ispc_src), "-O2", f"--target={target}",
                                        "--opt=disable-fma", "-o", str(obj)],
                                       capture_output=True, text=True, errors="replace")
                    tc.write_text(tdir / "ispc.log", (r.stdout or "") + (r.stderr or ""))
                    if r.returncode:
                        return None, f"ispc failed, see {tdir / 'ispc.log'}"
                    exe_path = tdir / f"{k}_ispc{tc.EXE_SUFFIX}"
                    exe_path.unlink(missing_ok=True)
                    log = tdir / "cc.log"
                    ok, _ = ccs["clang"].compile([driver, obj], exe_path, opt=2, log=log)
                    return (exe_path, None) if ok and exe_path.exists() else (None, f"driver build failed, see {log}")
                jobs.append((k, "ispc", target, build))

    with ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        built = list(pool.map(lambda j: j[3](), jobs))

    if args.cpu is not None:
        pin(args.cpu)
    results = {}        # (kernel, column, label) -> (ms, checksum)
    for rnd in range(max(1, args.rounds)):
        for (k, col, label, _), (exe_path, err) in zip(jobs, built):
            key = (k, col, label)
            if err:
                errors[key] = err
            if key in errors:
                continue
            print(f"running {k} {col} {label} (round {rnd + 1})", file=sys.stderr, flush=True)
            ms, cs, err = run_exe(exe_path, args.reps)
            if not err and key in results and results[key][1] != cs:
                err = f"checksum {cs} after {results[key][1]} in an earlier round"
            if err:
                errors[key] = err
                results.pop(key, None)
            elif key not in results or ms < results[key][0]:
                results[key] = (ms, cs)

    # The report.
    print(f"Goose: {exe}")
    for name, cc in ccs.items():
        print(f"{name}: {cc.desc}")
    if ispc:
        print(f"ISPC: {ispc} (-O2 --opt=disable-fma)")
    print(f"best of {max(1, args.rounds)} runs of {args.reps} repetitions; ms, and in parentheses the speedup over "
          "Goose scalar of the same C build")
    print()
    print("| kernel | build | Goose scalar | Goose `simd for` | ISPC |")
    print("|---|---|---|---|---|")
    notes = []
    for k in kernels:
        for label, ccname, flags, target in builds:
            base = results.get((k, "scalar", label))

            def cell(col, lab):
                r = results.get((k, col, lab))
                if not r:
                    e = errors.get((k, col, lab))
                    if e:
                        notes.append(f"{k} {col} {lab}: {e}")
                        return "failed"
                    return ""
                ms, cs = r
                s = tc.num(ms, 1)
                if base and col != "scalar":
                    s += f" ({base[0] / ms:.2f}x)"
                if base and cs != base[1]:
                    s += " **checksum differs**"
                    notes.append(f"{k} {col} {lab}: checksum {cs}, Goose scalar's {base[1]}")
                return s
            ispc_cell = cell("ispc", target) if target and ispc else ""
            print(f"| {k} | {label} | {cell('scalar', label)} | {cell('simd', label)} | {ispc_cell} |")
    print()
    print("Checksums (Goose scalar under each build, ISPC per target):")
    for k in kernels:
        sums = sorted({r[1] for (kk, col, _), r in results.items() if kk == k and col == "scalar"})
        isp = {lab: r[1] for (kk, col, lab), r in results.items() if kk == k and col == "ispc"}
        print(f"- {k}: scalar {', '.join(sums) or '-'}" +
              "".join(f"; ISPC {t} {c}" for t, c in isp.items()))
    print()
    print("Compiler report (GOOSE_SPMD_REPORT=1):")
    for k in kernels:
        lines = reports.get(k, [])
        print(f"- {k}: " + ("; ".join(lines) if lines else "(nothing printed)"))
    if notes:
        print()
        print("Notes:")
        for n in dict.fromkeys(notes):
            print(f"- {n}")


if __name__ == "__main__":
    main()
