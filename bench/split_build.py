"""Compare warm native builds of one pinned Goose program.

Example: python bench/split_build.py --exe build/goose --runs 5 path/main.goose
Add --verify-args (last, followed by the program's arguments, or nothing)
to measure executable runtime and check its stdout. For a program that
writes a deterministic output file, use --verify-output result.wasm and
include {out} in --verify-args. The executable is not run by default.
"""
import argparse
import hashlib
import json
import os
import platform
import re
import statistics
import subprocess
import tempfile
import time
from pathlib import Path


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path)
    p.add_argument("--exe", required=True, type=Path)
    p.add_argument("--runs", type=int, default=5)
    p.add_argument("--units", type=int, nargs="+", default=[1, 4, 8])
    p.add_argument("--cc", default=None)
    p.add_argument("--stdlib", type=Path)
    p.add_argument("--verify-cwd", type=Path, help="working directory of the built program")
    p.add_argument("--verify-output", metavar="FILENAME",
                   help="compare this generated file instead of stdout (requires {out})")
    p.add_argument("--verify-args", nargs=argparse.REMAINDER,
                   help="run each executable with these arguments; must be last")
    args = p.parse_args()
    if args.runs < 1 or any(n < 1 or n > 32 for n in args.units):
        p.error("runs must be positive and units must be from 1 to 32")
    units = list(dict.fromkeys(args.units))
    if 1 not in units or len(units) < 2:
        p.error("include 1 and at least one other unit count")
    units.remove(1)
    units.insert(0, 1)
    if args.verify_output:
        if (Path(args.verify_output).name != args.verify_output
                or args.verify_output in (".", "..", "bench", "home")):
            p.error("--verify-output must be a filename within the temporary directory")
        if args.verify_args is None or not any("{out}" in a for a in args.verify_args):
            p.error("--verify-output requires {out} in --verify-args")
    elif args.verify_args is not None and any("{out}" in a for a in args.verify_args):
        p.error("{out} requires --verify-output")
    exe, source = args.exe.resolve(), args.source.resolve()
    stdlib = args.stdlib.resolve() if args.stdlib else None
    cwd = args.verify_cwd.resolve() if args.verify_cwd else Path.cwd()
    times = {n: [] for n in units}
    actual = {}
    expected = None
    with tempfile.TemporaryDirectory(prefix="goose-split-bench-") as tmp:
        root = Path(tmp)
        out = root / ("bench.exe" if os.name == "nt" else "bench")
        result = root / args.verify_output if args.verify_output else None
        env = dict(os.environ, GOOSE_HOME=str(root / "home"))

        def run(argv, cwd=None):
            r = subprocess.run(argv, capture_output=True, env=env, cwd=cwd)
            if r.returncode:
                raise RuntimeError(f"{argv}: exit {r.returncode}:\n"
                                   + (r.stdout + r.stderr).decode(errors="replace"))
            return r.stdout

        print(run([str(exe), "version"]).decode().strip())
        tc_cmd = [str(exe), "toolchain", "--json"]
        if args.cc:
            tc_cmd += ["--cc", args.cc]
        tools = json.loads(run(tc_cmd))
        print(f"C compiler: {tools['cc']['path']} ({tools['cc']['version']})")
        print(f"Host: {platform.platform()}, {os.cpu_count()} logical CPUs")
        print(f"Source: {source}; stdlib: {stdlib or '(default)'}")
        print("Using a fresh temporary GOOSE_HOME, warmed for each configuration.", flush=True)

        def build(n):
            if out.exists():
                out.unlink()
            argv = [str(exe), "build", "-O2", "--stats",
                    "--split", str(n), "-o", str(out), str(source)]
            if args.cc:
                argv += ["--cc", args.cc]
            if stdlib:
                argv += ["--stdlib", str(stdlib)]
            start = time.perf_counter()
            stdout = run(argv).decode(errors="replace")
            elapsed = time.perf_counter() - start
            if not out.is_file():
                raise RuntimeError("build succeeded without creating a new executable")
            match = re.search(r"split generated C into (\d+) units", stdout)
            count = int(match[1]) if match else 1
            if n in actual and actual[n] != count:
                raise RuntimeError(f"unit count changed for {n}: {actual[n]} -> {count}")
            actual[n] = count
            phases = re.search(r"build phases: goose=([\d.]+) native=([\d.]+)", stdout)
            if not phases:
                raise RuntimeError("missing phase timings from the experimental compiler")
            return elapsed, float(phases[1]), float(phases[2])

        def verify(n):
            nonlocal expected
            if args.verify_args is None:
                return None
            argv = [str(out)] + args.verify_args
            if result is not None:
                if result.exists():
                    result.unlink()
                argv = [a.replace("{out}", str(result)) for a in argv]
            start = time.perf_counter()
            stdout = run(argv, cwd=cwd)
            elapsed = time.perf_counter() - start
            if result is not None and not result.is_file():
                raise RuntimeError(f"program did not create {result.name}")
            digest = hashlib.sha256(result.read_bytes() if result else stdout).hexdigest()
            if expected is None:
                expected = digest
            elif digest != expected:
                raise RuntimeError(f"program output differs for {n} requested units: "
                                   f"{digest} != {expected}")
            return elapsed

        # Warm the runtime/native package cache before timing. Rotate and
        # alternate the measurement order rather than grouping by unit count.
        for n in units:
            build(n)
            verify(n)
        for i in range(args.runs):
            order = units[i % len(units):] + units[:i % len(units)]
            if i % 2:
                order.reverse()
            for n in order:
                elapsed, goose, native = build(n)
                runtime = verify(n)
                times[n].append((elapsed, goose, native, runtime))
                print(f"run {i + 1}: {n} requested / {actual[n]} actual units: "
                      f"build {elapsed:.3f}s (Goose {goose:.3f}s, native {native:.3f}s)"
                      + (f"; run {runtime:.3f}s" if runtime is not None else ""), flush=True)
    print("median (seconds; native includes package/runtime build and link):")
    baseline = statistics.median(row[0] for row in times[1])
    for n in units:
        total, goose, native = (statistics.median(row[i] for row in times[n]) for i in range(3))
        print(f"{n} requested / {actual[n]} actual units: build {total:.3f}, "
              f"Goose {goose:.3f}, native {native:.3f}, speedup {baseline / total:.2f}x"
              + (f", run {statistics.median(row[3] for row in times[n]):.3f}"
                 if args.verify_args is not None else ""))
    if not any(count > 1 for count in actual.values()):
        raise RuntimeError("no multi-unit build was exercised")
    if expected is not None:
        print(f"All executable outputs matched (SHA-256 {expected})")
    else:
        print("Executable runtime and output NOT checked (no --verify-args).")


if __name__ == "__main__":
    main()
