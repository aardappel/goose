"""Deferred functions (§7.15): a `defer fn` declared by an imported file and
given its body by the importing program with `fulfill fn` runs like any
function, under the C backend and the JIT alike — while a program whose
reachable code calls an unfulfilled one is rejected with the call site
named, though `goose check` passes: a library checks without its fulfillers,
and the requirement binds to the fully compiled program, which a check is
not."""
import subprocess
from pathlib import Path

import toolchain as tc

LIB = '''\
namespace lib;

// Filled in by main.goose; the library itself calls it from baz().
defer fn bar(x: i64 = 2) -> i64;

fn baz() { print("baz ", bar(3), " and default ", bar()); }
'''

MAIN = '''\
import lib;

fulfill fn lib::bar(x: i64) -> i64 { x * x }

fn main() { lib::baz(); }
'''

UNFULFILLED = '''\
import lib;

fn main() { lib::baz(); }
'''

EXPECTED = "baz 9 and default 4"


def check_defer_fulfill(exe, cc, base, *, jit, runtime, extra=()):
    base = (Path(base) / "defer-fulfill").resolve()
    base.mkdir(parents=True, exist_ok=True)
    tc.write_text(base / "lib.goose", LIB)
    main = base / "main.goose"
    unfulfilled = base / "unfulfilled.goose"
    tc.write_text(main, MAIN)
    tc.write_text(unfulfilled, UNFULFILLED)

    def run(command, cwd=base, want=None, code=None):
        r = subprocess.run([str(a) for a in command], cwd=cwd, capture_output=True,
                           text=True, errors="replace", timeout=600)
        text = r.stdout + r.stderr
        if (code is not None and r.returncode != code) or tc.sanitizer_failure(r.stderr) or (
                want is not None and r.stdout.strip() != want):
            raise RuntimeError(f"defer/fulfill: {command[1] if len(command) > 1 else ''} "
                               f"(exit {r.returncode})\n{text}")
        return text

    # The fulfilled program runs: through the C it wrote and a build of it,
    # and through the JIT in-process, whichever this machine provides.
    if jit:
        run([exe, "run", main], want=EXPECTED, code=0)
    if cc:
        cfile = base / "main.c"
        run([exe, "-O2", "-o", cfile, main], code=0)
        binary = base / ("main" + tc.EXE_SUFFIX)
        ok, log = cc.compile(cfile, binary, opt=2, extra=extra,
                             strict_decls=True, runtime=runtime)
        if not ok:
            raise RuntimeError(f"defer/fulfill: a fulfilled program builds:\n{log}")
        run([binary], want=EXPECTED, code=0)

    # The program whose reachable code calls the unfulfilled defer: the
    # check passes, and every compile that emits the call rejects it,
    # naming the call site in the library's own code.
    def reject(command, path):
        r = subprocess.run([str(a) for a in command], cwd=base, capture_output=True,
                           text=True, errors="replace", timeout=600)
        text = r.stdout + r.stderr
        if r.returncode != 1 or tc.sanitizer_failure(r.stderr) or \
                "error: defer fn lib::bar is not fulfilled" not in text:
            raise RuntimeError(f"defer/fulfill: {path}:\n{text}")

    run([exe, "check", unfulfilled], code=0)
    reject([exe, "-O2", "-o", base / "unfulfilled.c", unfulfilled], "-o unfulfilled.c")
    if jit:
        reject([exe, "run", unfulfilled], "run unfulfilled")
