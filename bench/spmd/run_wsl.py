#!/usr/bin/env python3
"""run_wsl.py: the lowered `simd for` kernels and the spmd fixtures under gcc
and clang in WSL, with the lane layer on and off.

Run it on Windows. The Goose compiler under test (this tree's
build/Release/goose.exe by default) writes standalone C for each kernel of
bench/spmd/kernels and each test/codegen/spmd_*.goose, under build/spmd-wsl;
then this script runs itself in WSL (`wsl.exe -e python3 ... --linux`),
which builds every C file with each compiler at each level, with
-DGS_SPMD=0 (the scalar loop) and -DGS_SPMD=1 (the lowered loop), the flags
being Goose's own for a Linux build (`cc -O2 ... -lm -pthread -ldl`,
Builder::CFlags and SystemLibs; float contraction is off through the
runtime's pragma), and

  - runs each kernel, one program at a time, `--rounds` times with `--reps`
    timed repetitions each, keeping the best time, and prints a table of
    milliseconds and speedups with the checksums, which must agree across
    every build of a kernel;
  - runs each fixture and compares its stdout with test/expected/<name>.out,
    and for one with a .aborts marker, its failing exit and the lines of
    test/expected/<name>.stderr in its stderr.

Levels: base (x86-64, SSE2), avx2 (-mavx2 -mfma), avx512 (-mavx512f
-mavx512bw -mavx512dq -mavx512vl -mfma), each with the versions of a function
capped at it (-DGS_SIMD), and versions: no flags, the version picked at run
time.

Options:
  --exe <goose.exe>   the compiler under test
  --kernels a,b       only these kernels (default all of them)
  --cc gcc,clang      the C compilers (default both)
  --levels a,b        the levels (default all four)
  --reps N            timed repetitions inside each program (default 15)
  --rounds N          runs of each program, interleaved (default 2)
  --cpu N             pin every run to this WSL CPU (taskset)
  --no-fixtures / --no-kernels
  --extra "<flags>"   more C flags for every build
  --jobs N            parallel C builds (default 8); runs are one at a time

Timings are only as good as the machine is idle: run it alone.
"""
import argparse
import json
import os
import re
import shlex
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

here = Path(__file__).resolve().parent
repo = here.parents[1]

KERNELS = ["mandelbrot", "mandelbrot_i64", "mandelbrot_bound", "branchy", "stencil", "aobench",
           "volume", "options", "noise", "particles", "rayhit"]
# A function with a `simd for` has a version for each level above the one its
# C is built for and picks one at run time, so a level's build caps the
# versions at that level (GS_SIMD): its loops then run that level's lanes on
# any CPU. `versions` is the default build, where the function chooses.
LEVELS = {
    "base": ["-DGS_SIMD=0"],
    "avx2": ["-mavx2", "-mfma", "-DGS_SIMD=1"],
    "avx512": ["-mavx512f", "-mavx512bw", "-mavx512dq", "-mavx512vl", "-mfma"],
    "versions": [],
}
CFLAGS = ["-O2"]
LIBS = ["-lm", "-pthread", "-ldl"]


def wsl_path(p):
    p = Path(p).resolve()
    drive = p.drive.rstrip(":").lower()
    return f"/mnt/{drive}" + p.as_posix()[len(p.drive):]


def windows_side(args):
    exe = Path(args.exe) if args.exe else repo / "build" / "Release" / "goose.exe"
    out = repo / "build" / "spmd-wsl"
    (out / "fix").mkdir(parents=True, exist_ok=True)
    kernels = args.kernels.split(",") if args.kernels else KERNELS
    fixtures = sorted((repo / "test" / "codegen").glob("spmd_*.goose"))
    env = dict(os.environ, GOOSE_SPMD_REPORT="1")
    report = []
    units = []
    for k in [] if args.no_kernels else kernels:
        units.append(("kernel", k, here / "kernels" / f"{k}.goose", out / f"{k}.c"))
    for f in [] if args.no_fixtures else fixtures:
        units.append(("fixture", f.stem, f, out / "fix" / f"{f.stem}.c"))
    plan = {"kernels": [], "fixtures": []}
    failed = False
    for kind, name, src, cfile in units:
        r = subprocess.run([str(exe), "-O2", "--standalone", "-o", str(cfile), str(src)],
                           capture_output=True, text=True, errors="replace", env=env)
        lines = [l.strip() for l in (r.stdout + r.stderr).splitlines() if "simd for" in l]
        report += lines
        if r.returncode != 0:
            print(f"goose failed on {src}:\n{r.stdout}{r.stderr}")
            failed = True
            continue
        if not re.search(r"^\s+#if GS_SPMD$", cfile.read_text(encoding="utf-8"), re.M):
            print(f"{name}: no simd for was lowered")
        entry = {"name": name, "c": wsl_path(cfile)}
        if kind == "fixture":
            exp = repo / "test" / "expected"
            entry["out"] = wsl_path(exp / f"{name}.out")
            entry["aborts"] = (exp / f"{name}.aborts").exists()
            if (exp / f"{name}.stderr").exists():
                entry["stderr"] = wsl_path(exp / f"{name}.stderr")
        plan["kernels" if kind == "kernel" else "fixtures"].append(entry)
    plan.update(cc=args.cc.split(","), levels=args.levels.split(","), reps=args.reps,
                rounds=args.rounds, cpu=args.cpu, extra=shlex.split(args.extra),
                jobs=args.jobs, dir=wsl_path(out), goose=str(exe))
    planfile = out / "plan.json"
    planfile.write_text(json.dumps(plan, indent=1), encoding="utf-8")
    print("Compiler report (GOOSE_SPMD_REPORT=1):")
    for l in report:
        print(f"- {l}")
    print(flush=True)
    r = subprocess.run(["wsl.exe", "-e", "python3", wsl_path(Path(__file__)), "--linux",
                        wsl_path(planfile)])
    sys.exit(r.returncode or int(failed))


def sh(argv, **kw):
    return subprocess.run(argv, capture_output=True, text=True, errors="replace", **kw)


def linux_side(planfile):
    plan = json.loads(Path(planfile).read_text())
    d = Path(plan["dir"]) / "bin"
    d.mkdir(parents=True, exist_ok=True)
    ccs = plan["cc"]
    levels = plan["levels"]
    for cc in ccs:
        print(f"{cc}: {sh([cc, '--version']).stdout.splitlines()[0]}")
    print(f"flags: {' '.join(CFLAGS + plan['extra'])} <level> -DGS_SPMD=0|1 ... {' '.join(LIBS)}")
    builds = []     # (kind, entry, cc, level, on, exe)
    for kind in ("kernels", "fixtures"):
        for e in plan[kind]:
            for cc in ccs:
                for lv in levels:
                    for on in (0, 1):
                        exe = d / f"{e['name']}-{cc}-{lv}-{on}"
                        builds.append((kind, e, cc, lv, on, exe))

    def build(b):
        kind, e, cc, lv, on, exe = b
        exe.unlink(missing_ok=True)
        r = sh([cc] + CFLAGS + plan["extra"] + LEVELS[lv] + [f"-DGS_SPMD={on}", e["c"], "-o",
                                                             str(exe)] + LIBS)
        return None if r.returncode == 0 and exe.exists() else (r.stdout + r.stderr)[:2000]

    with ThreadPoolExecutor(max_workers=plan["jobs"]) as pool:
        errs = list(pool.map(build, builds))
    failed = 0
    for b, err in zip(builds, errs):
        if err:
            failed += 1
            print(f"build failed: {b[1]['name']} {b[2]} {b[3]} GS_SPMD={b[4]}\n{err}")

    pin = ["taskset", "-c", str(plan["cpu"])] if plan["cpu"] is not None else []

    # Fixtures.
    fixbuilds = [(b, e) for b, e in zip(builds, errs) if b[0] == "fixtures"]
    if fixbuilds:
        print()
        print("Fixtures:")
        bad = 0
        for (kind, e, cc, lv, on, exe), err in fixbuilds:
            label = f"{e['name']} {cc} {lv} GS_SPMD={on}"
            if err:
                bad += 1
                continue
            r = sh(pin + [str(exe)], timeout=300)
            want = Path(e["out"]).read_text().rstrip("\n")
            why = []
            if e["aborts"] != (r.returncode != 0):
                why.append(f"exit {r.returncode}")
            if "stderr" in e:
                for m in Path(e["stderr"]).read_text().splitlines():
                    if m.strip() and m.strip() not in r.stderr:
                        why.append(f"stderr lacks {m.strip()!r}")
            if r.stdout.rstrip("\n") != want:
                why.append("stdout differs")
            if why:
                bad += 1
                failed += 1
                print(f"  FAIL {label}: {'; '.join(why)}\n    stderr: {r.stderr.strip()[:300]}")
        print(f"  {len(fixbuilds) - bad} of {len(fixbuilds)} fixture runs pass")

    # Kernels: every program once per round, in the same order each round.
    kb = [(b, e) for b, e in zip(builds, errs) if b[0] == "kernels" and not e]
    if not kb:
        return 1 if failed else 0
    best = {}
    sums = {}
    for rnd in range(plan["rounds"]):
        for (kind, e, cc, lv, on, exe), _ in kb:
            key = (e["name"], cc, lv, on)
            r = sh(pin + [str(exe), str(plan["reps"])], timeout=1800)
            t = re.search(r"^time_ms\s+([0-9.eE+-]+)", r.stdout, re.M)
            c = re.search(r"^checksum\s+([0-9a-fA-F]+)", r.stdout, re.M)
            if r.returncode or not t or not c:
                print(f"run failed: {key}: exit {r.returncode} {r.stdout[:200]} {r.stderr[:200]}")
                failed += 1
                continue
            ms = float(t.group(1))
            print(f"round {rnd + 1}: {' '.join(map(str, key))}: {ms}", file=sys.stderr, flush=True)
            best[key] = min(best.get(key, ms), ms)
            sums.setdefault(e["name"], {}).setdefault(c.group(1).lower(), []).append(key)

    print()
    print(f"best of {plan['rounds']} x {plan['reps']} runs; ms. speedup = layer off / layer on; "
          "the last column is gcc's lowered time over clang's")
    print()
    print("| kernel | level | compiler | layer off (scalar) | layer on (lowered) | speedup | gcc/clang lowered |")
    print("|---|---|---|---|---|---|---|")
    names = [e["name"] for e in plan["kernels"]]
    for k in names:
        for lv in levels:
            for cc in ccs:
                off = best.get((k, cc, lv, 0))
                on = best.get((k, cc, lv, 1))
                sp = f"{off / on:.2f}x" if off and on else ""
                ratio = ""
                if cc == "gcc" and "clang" in ccs:
                    cl = best.get((k, "clang", lv, 1))
                    if cl and on:
                        ratio = f"{on / cl:.2f}"
                f = (lambda v: f"{v:.1f}" if v else "failed")
                print(f"| {k} | {lv} | {cc} | {f(off)} | {f(on)} | {sp} | {ratio} |")
    print()
    print("Checksums:")
    ok = True
    for k in names:
        s = sums.get(k, {})
        if len(s) == 1:
            print(f"- {k}: {next(iter(s))} in every successful run")
        else:
            ok = False
            for c, keys in s.items():
                print(f"- {k}: {c} from {sorted(set(' '.join(map(str, x)) for x in keys))}")
    return 0 if ok and not failed else 1


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--linux":
        sys.exit(linux_side(sys.argv[2]))
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe")
    ap.add_argument("--kernels")
    ap.add_argument("--cc", default="gcc,clang")
    ap.add_argument("--levels", default="base,avx2,avx512,versions")
    ap.add_argument("--reps", type=int, default=15)
    ap.add_argument("--rounds", type=int, default=2)
    ap.add_argument("--cpu", type=int)
    ap.add_argument("--no-fixtures", action="store_true")
    ap.add_argument("--no-kernels", action="store_true")
    ap.add_argument("--extra", default="")
    ap.add_argument("--jobs", type=int, default=8)
    windows_side(ap.parse_args())


if __name__ == "__main__":
    main()
