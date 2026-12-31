"""Trees held inline in one array (docs/goose_spec.md §3.4) against the forms
Goose had before: a pool of linked nodes, and for the quadtree a flat array in
depth-first order.

python bench/nested_growth.py --exe build/Release/goose.exe
Each program of bench/nested_growth/ generates its input, and runs each of its
phases several times over, keeping the fastest. A process per sample, the
programs of a workload in turn; the figure is the median over the samples.
Every variant must compute the same result in each phase. Sources, executables
and results.json go under build/nested-growth-bench.
"""
import argparse
import json
import shutil
import statistics
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WORKLOADS = {
    "json": ["nested", "linked", "std"],
    "sexp": ["nested", "linked"],
    "expr": ["nested", "linked"],
    "calc": ["nested", "direct", "linked"],
    "quad": ["nested", "direct", "linked", "flat"],
    "trie": ["nested", "linked"],
    "trees": ["nested", "direct", "linked"],
}


def run(cmd):
    p = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, timeout=300)
    if p.returncode:
        raise SystemExit(f"{' '.join(map(str, cmd))}\n{p.stdout}{p.stderr}")
    return p.stdout


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--cc", default="", help="the C compiler (goose build --cc)")
    ap.add_argument("--samples", type=int, default=5)
    ap.add_argument("--only", nargs="*", choices=WORKLOADS, default=list(WORKLOADS))
    ap.add_argument("--affinity", type=lambda s: int(s, 0), default=0,
                    help="processors to run on, as a mask (Windows)")
    ap.add_argument("--out", type=Path, default=ROOT / "build" / "nested-growth-bench")
    args = ap.parse_args()
    if args.affinity:
        import ctypes
        k = ctypes.windll.kernel32
        k.GetCurrentProcess.restype = ctypes.c_void_p
        if not k.SetProcessAffinityMask(ctypes.c_void_p(k.GetCurrentProcess()),
                                        ctypes.c_size_t(args.affinity)):
            raise SystemExit("cannot set the affinity")
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    for f in [*(ROOT / "bench" / "nested_growth").glob("*.goose"),
              ROOT / "bench" / "goose" / "rng.goose"]:
        shutil.copyfile(f, out / f.name)
    exe = Path(args.exe).resolve()
    results = {}
    for work in args.only:
        variants = WORKLOADS[work]
        bins = {}
        for v in variants:
            bins[v] = out / f"{work}_{v}.exe"
            run([exe, "build", "-o", bins[v], *(["--cc", args.cc] if args.cc else []),
                 out / f"{work}_{v}.goose"])
        rows = {v: {} for v in variants}
        checks = None
        for _ in range(args.samples):
            for v in variants:
                result = {}
                for line in run([bins[v]]).split("\n"):
                    if not line.strip():
                        continue
                    phase, value, check = line.split()
                    if phase == "check":
                        phase = f"check {value}"
                    else:
                        rows[v].setdefault(phase, []).append(int(value))
                    result[phase] = check
                if checks is None:
                    checks = result
                elif result != checks:
                    raise SystemExit(f"{work}: {v} computes {result}, expected {checks}")
        base = {p: statistics.median(ts) for p, ts in rows["nested"].items()}
        print(f"{work:<8}" + "".join(f"{p:>22}" for p in base))
        for v in variants:
            cells = ""
            for p in base:
                m = statistics.median(rows[v][p])
                text = f"{m / 1e6:.2f} " + ("MB" if p == "bytes" else "ms")
                cells += f"{text + f' ({m / base[p]:.2f}x)':>22}"
            print(f"  {v:<6}{cells}", flush=True)
        results[work] = rows
    (out / "results.json").write_text(json.dumps(results, indent=1))


if __name__ == "__main__":
    main()
