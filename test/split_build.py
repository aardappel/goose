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

        def invoke(argv):
            return subprocess.run([str(a) for a in argv], cwd=root, env=env,
                                  capture_output=True, text=True, errors="replace", timeout=600)

        def run(argv):
            r = invoke(argv)
            if r.returncode:
                raise RuntimeError(f"split build: {argv}: exit {r.returncode}:\n{r.stdout}{r.stderr}")
            return r.stdout

        def reject(argv, diagnostic):
            r = invoke(argv)
            if r.returncode != 1 or diagnostic not in r.stdout + r.stderr:
                raise RuntimeError(f"expected {diagnostic!r} from {argv}:\n{r.stdout}{r.stderr}")

        # These include long-distance return channels and merged C bodies,
        # root struct headers, global arrays, thread-local stacks and queues,
        # and packed embedded data with no need for SDL or a GPU.
        fixtures = ["codegen/merged_specs.goose", "codegen/root_split_params.goose",
                    "lifetimes/shrink_liveness_replayed.goose", "threads/zero_size_messages.goose",
                    "gfx/gfx_shader_sources.goose"]
        # Also exercise Goose's own optimizer; the recursive and multi-result
        # helpers in root_split_params remain out of line at -O2.
        cases = [(name, "-O0") for name in fixtures] + [("codegen/root_split_params.goose", "-O2")]
        for name, opt in cases:
            source = here / name
            expected = (here / "expected" / f"{source.stem}.out").read_text(encoding="utf-8")
            # Goose -O0 keeps the specializations visible; Clang always
            # compiles at -O2 here. Both builds must print the fixture's output.
            app = root / ("probe" + tc.EXE_SUFFIX)
            single = [exe, "build", "--cc", "clang", opt, "--split", "1", "-o", app, source]
            run(single)
            if run([app]) != expected:
                raise RuntimeError(f"single-unit build output differs for {name}")
            split = [exe, "build", "--cc", "clang", opt, "--stats", "--split", "2", "-o", app, source]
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
        # The root's generated name used to collide with the first extra
        # C file. Exercise the name through the real driver and linker.
        source = root / "goose_split_1.goose"
        tc.write_text(source, 'extern "probe" { fn step(n: i64) -> i64; }\n'
                              'extern fn linked_step(n: i64) -> i64;\n'
                              'fn a() -> i64 { return step(linked_step(2)); }\n'
                              'fn b() -> i64 { return step(linked_step(3)); }\n'
                              'fn main() { print(a(), " ", b()); }\n')
        # An ordinary sidecar C object/response file must also reach the link.
        tc.write_text(root / "linked.c", "#include <stdint.h>\nstatic int64_t value;\n"
                                        "int64_t linked_step(int64_t n) { return value += n; }\n")
        tc.write_text(source.with_suffix(".build"), f'dylibs = ["probe=./{lib.name}"];\n'
                                                  'c_sources = ["linked.c"];\n')
        build = [exe, "build", "--cc", "clang", "-O0", "-o", app, source]
        run(build)
        if run([app]) != "2 7\n":
            raise RuntimeError("ordinary build: dynamic extern binding differs")
        cfiles = list((root / "home" / "build" / "prog").glob("goose_split_1-*/goose_split_1.c"))
        if len(cfiles) != 1:
            raise RuntimeError("ordinary build: expected one owner C file")
        cfile = cfiles[0]
        ordinary_c = cfile.read_bytes()
        run(build + ["--split", "1"])
        if cfile.read_bytes() != ordinary_c or run([app]) != "2 7\n":
            raise RuntimeError("--split 1 differs from the ordinary build")
        env["GOOSE_PROGRESS"] = "live"
        out = run(build + ["--stats", "--split", "2"])
        env.pop("GOOSE_PROGRESS")
        if "split generated C into 2 units" not in out or "build phases:" not in out:
            raise RuntimeError("dynamic extern test did not split or report phases")
        if not Path(str(cfile) + ".part.1.c").is_file() or run([app]) != "2 7\n":
            raise RuntimeError("split build: dynamic extern binding or unit filenames differ")

        reject(build + ["--split", "0"], "--split takes a number")
        reject(build + ["--split", "33"], "--split takes a number")
        reject(build + ["--split"], "--split takes a number")
        reject([exe, "run", "--split", "2", source], "--split is an option of goose build")
        reject(build + ["--split", "2", "--debug"], "--split needs an optimized goose build")
        reject(build + ["--split", "2", "--standalone"], "--split needs an optimized goose build")
        reject(build + ["--split", "2", "-DGS_SPLIT_OWNER"], "--split reserves the C define")
        reject(build + ["--split", "2", "--include", "probe.h"], "--split does not yet support")
    return None
