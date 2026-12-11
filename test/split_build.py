"""Opt-in optimized Clang native builds must keep the one-unit program's
observable behavior, including merged specializations and shared state."""
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

import toolchain as tc


def check_split_build(exe, base):
    if tc.IS_WINDOWS:
        return "not supported on Windows"
    if not shutil.which("clang"):
        return "no clang"
    if (os.cpu_count() or 1) < 2:
        return "one logical CPU"
    exe = Path(exe).resolve()
    here = tc.REPO_ROOT / "test"
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="split-build-", dir=base) as tmp:
        root = Path(tmp)
        env = dict(os.environ)
        env["GOOSE_HOME"] = str(root / "home")

        def run(argv):
            r = subprocess.run([str(a) for a in argv], cwd=root, env=env,
                               capture_output=True, text=True, errors="replace", timeout=600)
            if r.returncode:
                raise RuntimeError(f"split build: {argv}: exit {r.returncode}:\n{r.stdout}{r.stderr}")
            return r.stdout

        # These include long-distance return channels and merged C bodies,
        # root struct headers, global arrays, thread-local stacks and queues,
        # and packed embedded data with no need for SDL or a GPU.
        fixtures = ["codegen/merged_specs.goose", "codegen/root_split_params.goose",
                    "lifetimes/shrink_liveness_replayed.goose", "threads/zero_size_messages.goose",
                    "gfx/gfx_shader_sources.goose"]
        for name in fixtures:
            source = here / name
            expected = (here / "expected" / f"{source.stem}.out").read_text(encoding="utf-8")
            # Goose -O0 keeps the specializations visible; Clang still
            # compiles at -O2. Both modes must print the fixture's output.
            app = root / ("probe" + tc.EXE_SUFFIX)
            single = [exe, "build", "--cc", "clang", "-O0", "--split", "1", "-o", app, source]
            run(single)
            if run([app]) != expected:
                raise RuntimeError(f"single-unit build output differs for {name}")
            split = [exe, "build", "--cc", "clang", "-O0", "--stats", "--split", "2", "-o", app, source]
            out = run(split)
            if "split generated C into 2 units" not in out:
                raise RuntimeError(f"did not exercise two units for {name}:\n{out}")
            if run([app]) != expected:
                raise RuntimeError(f"split-unit build output differs for {name}")

        # Dynamic extern slots must point to the one set of resolved
        # addresses even when the calls are in separate C units.
        lib = root / ("libsplit_probe.dylib" if tc.IS_MACOS else "libsplit_probe.so")
        cfile = root / "probe.c"
        tc.write_text(cfile, "#include <stdint.h>\nstatic int64_t value;\n"
                             "int64_t step(int64_t n) { return value += n; }\n")
        flag = "-dynamiclib" if tc.IS_MACOS else "-shared"
        run(["clang", flag, "-fPIC", "-O2", "-o", lib, cfile])
        source = root / "dynamic.goose"
        tc.write_text(source, 'extern "probe" { fn step(n: i64) -> i64; }\n'
                              'fn a() -> i64 { return step(2); }\n'
                              'fn b() -> i64 { return step(3); }\n'
                              'fn main() { print(a(), " ", b()); }\n')
        tc.write_text(root / "dynamic.build", f'dylibs = ["probe=./{lib.name}"];\n')
        for n in (1, 2):
            out = run([exe, "build", "--cc", "clang", "-O0", "--stats", "--split", n,
                       "-o", app, source])
            if n == 2 and "split generated C into 2 units" not in out:
                raise RuntimeError("dynamic extern test did not split")
            if run([app]) != "2 5\n":
                raise RuntimeError("split build: dynamic extern binding differs")
    return None
