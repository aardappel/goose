#!/usr/bin/env python3
"""run.py [--reps=N] [--ispc=<dir with ispc.exe>]

Builds mandel_hand.c with every C compiler found, at each instruction-set
level, beside ISPC's code for the same kernel where ispc is given, and prints
each build's times. Run it alone on an idle machine.
"""
import subprocess
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
repo = here.parents[2]
sys.path.insert(0, str(repo / "scripts"))
import toolchain as tc  # noqa: E402

reps = 15
ispc = None
for a in sys.argv[1:]:
    if a.startswith("--reps="):
        reps = int(a[7:])
    if a.startswith("--ispc="):
        ispc = Path(a[7:]) / ("ispc.exe" if sys.platform == "win32" else "ispc")

tc.setup_console()
out = repo / "build" / "spmd_hand"
out.mkdir(parents=True, exist_ok=True)
src = here / "mandel_hand.c"

# (label, flags in the msvc style, flags in the cc style, ispc target)
LEVELS = [
    ("sse2", [], [], "sse2-i32x4"),
    ("avx2", ["/arch:AVX2"], ["-mavx2"], "avx2-i32x8"),
    ("avx512", ["/arch:AVX512"], ["-mavx512f", "-mavx512bw", "-mavx512dq", "-mavx512vl"],
     "avx512skx-x16"),
]

for name, cc in tc.find_ccs().items():
    for label, msvc, gnu, target in LEVELS:
        extra = list(msvc if cc.style == "msvc" else gnu)
        defines = []
        objs = []
        if ispc and name != "v145":
            obj = out / f"mandel_ispc_{label}{'.obj' if sys.platform == 'win32' else '.o'}"
            r = subprocess.run([str(ispc), str(here / "mandel.ispc"), "-O2", f"--target={target}",
                                "--opt=disable-fma", "-o", str(obj)], capture_output=True, text=True)
            if r.returncode:
                print(f"ispc {target} failed:\n{r.stderr}")
            else:
                objs.append(obj)
                defines.append("HAVE_ISPC")
        exe = out / f"mandel-{name}-{label}{tc.EXE_SUFFIX}"
        exe.unlink(missing_ok=True)
        ok = cc.compile([src] + objs, exe, opt=2, defines=defines, extra=extra,
                        log=out / f"mandel-{name}-{label}.cc.log")
        if not exe.exists():
            print(f"== {name} {label}: build failed, see {out / f'mandel-{name}-{label}.cc.log'}")
            continue
        print(f"== {name} {label}", flush=True)
        r = subprocess.run([str(exe), str(reps)], capture_output=True, text=True)
        print(r.stdout.rstrip(), flush=True)
