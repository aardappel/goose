"""Compare warm optimized Clang build times with explicit C unit counts.

Example: python bench/split_build.py --exe build/goose --runs 5 path/to/main.goose
Use a pinned checkout of the program. The executable is not run by default.
"""
import argparse
import statistics
import re
import subprocess
import tempfile
import time
from pathlib import Path


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path)
    p.add_argument("--exe", required=True, type=Path)
    p.add_argument("--runs", type=int, default=5)
    p.add_argument("--units", nargs="+", type=int, default=[1, 4, 8])
    p.add_argument("--cc", default="clang")
    args = p.parse_args()
    if args.runs < 1 or not args.units or any(n < 1 or n > 32 for n in args.units):
        p.error("runs must be positive and units must be from 1 to 32")
    exe, source = args.exe.resolve(), args.source.resolve()
    units = list(dict.fromkeys(args.units))
    times = {n: [] for n in units}
    actual = {}
    with tempfile.TemporaryDirectory(prefix="goose-split-bench-") as tmp:
        out = Path(tmp) / "bench"

        def build(n):
            argv = [str(exe), "build", "--cc", args.cc, "-O2", "--stats",
                    "--split", str(n), "-o", str(out), str(source)]
            start = time.perf_counter()
            r = subprocess.run(argv, capture_output=True, text=True)
            elapsed = time.perf_counter() - start
            if r.returncode:
                raise RuntimeError(r.stdout + r.stderr)
            match = re.search(r"split generated C into (\d+) units", r.stdout)
            count = int(match[1]) if match else 1
            if n in actual and actual[n] != count:
                raise RuntimeError(f"unit count changed for {n}: {actual[n]} -> {count}")
            actual[n] = count
            return elapsed

        # Warm the runtime/native package cache before timing. Rotate and
        # alternate the measurement order, rather than grouping by unit count.
        for n in units:
            build(n)
        for i in range(args.runs):
            order = units[i % len(units):] + units[:i % len(units)]
            if i % 2:
                order.reverse()
            for n in order:
                elapsed = build(n)
                times[n].append(elapsed)
                print(f"run {i + 1}: {n} requested unit(s): {elapsed:.3f}s", flush=True)
    print("median (seconds):")
    for n in units:
        print(f"{n} requested / {actual[n]} actual unit(s): {statistics.median(times[n]):.3f}")


if __name__ == "__main__":
    main()
