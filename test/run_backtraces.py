"""goose run -g's backtraces: an abort prints the Goose frames that led to
it after its usual message, innermost first, as `  at name (file.goose:LINE)`,
with C names shown as Goose names (a namespace's `ns::f`, an overload's
plain name); a crash in code TinyCC compiled prints a message and the same
frames, and exits 255. Without -g every program behaves as before: the same
first line and exit status, and no frames. TinyCC has no backtraces on
Windows, where the check is skipped; run_tests.py runs it only where it
runs the JIT.

The programs are written here rather than kept under test/, whose fixtures
are run by themselves."""
import os
import subprocess
import tempfile
from pathlib import Path

PROGRAMS = {
    "deep.goose": """\
// An index out of bounds three calls below main: the abort's backtrace
// names leaf, middle, outer and main with the line of each call.

fn leaf(xs: i64[:], i: i64) -> i64 {
    return xs[i];
}

fn middle(xs: i64[:], i: i64) -> i64 {
    let v = leaf(xs, i + 1);
    return v * 2;
}

fn outer(xs: i64[:]) -> i64 {
    var total: i64 = 0;
    for i in 0..xs.len {
        total = total + middle(xs, i);
    }
    return total;
}

fn main() {
    let xs = [1, 2, 3];
    print(outer(xs));
}
""",
    "geo.goose": """\
// The namespace assert.goose calls into.
namespace geo;

fn area(w: i64, h: i64) -> i64 {
    assert(w >= 0);
    return w * h;
}
""",
    "assert.goose": """\
// A failed assert in a namespaced function (geo.goose): its C name
// geo_area_g3 shows as geo::area.

import geo;

fn total(n: i64) -> i64 {
    var sum: i64 = 0;
    for i in 0..n {
        sum = sum + geo::area(2 - i, 3);
    }
    return sum;
}

fn main() {
    print(total(4));
}
""",
    "over.goose": """\
// Two overloads of f, whose C names are f_g_1 and f_g_2: both show as f.

fn f(x: i64) -> i64 {
    assert(x < 5);
    return x;
}

fn f(x: f64) -> f64 {
    return x + f(10);
}

fn main() {
    print(f(1));
    print(f(2.0));
}
""",
    "rec.goose": """\
// A recursion three deep that ends in an integer overflow, a check --debug
// turns on: each recursive call is a frame of its own.

recursive fn down(n: i64, x: i64) -> i64 {
    if n == 0 {
        return x * x;
    }
    return down(n - 1, x) + 1;
}

fn main() {
    print(down(3, 3037000500));
}
""",
    "crash.goose": """\
// A write through a null pointer in C of the user's own (crash.h, given
// with --include), since Goose itself has no unchecked access: a crash in
// code TinyCC compiled, and so with its frame.

extern fn crash_store(v: i64);

fn poke(v: i64) {
    crash_store(v);
}

fn main() {
    print("before");
    poke(7);
    print("after");
}
""",
    "overflow.goose": """\
// A native stack overflow: still the runtime's own message and status,
// with no frames, -g or not.

recursive fn deep(n: i64) -> i64 {
    var scratch: i64[64] = [0; 64];
    scratch[n % 64] = n;
    return deep(n + 1) + scratch[0];
}

fn main() {
    print(deep(0));
}
""",
    "crash.h": """\
/* A C function that writes through a null pointer, for a crash inside code
   TinyCC compiled. */
void crash_store(gs_i64 v) { *(volatile long long *)0 = v; }
""",
}

# (program, status without -g (None: killed by a signal), status with -g,
# what -g prints on stderr, goose options). The overflow check exists only
# under -g: the plain run of rec wraps and succeeds. The innermost frame of
# the crash is the user's C, which has a line but no .goose file. A native
# stack overflow stays the runtime's, which handles that fault itself.
CASES = [
    ("deep", 1, 1, """\
goose runtime error: index 3 out of bounds (length 3) (deep.goose:5)
  at leaf (deep.goose:5)
  at middle (deep.goose:9)
  at outer (deep.goose:16)
  at main (deep.goose:23)""", []),
    ("assert", 1, 1, """\
goose runtime error: assert failed (geo.goose:5)
  at geo::area (geo.goose:5)
  at total (assert.goose:9)
  at main (assert.goose:15)""", []),
    ("over", 1, 1, """\
goose runtime error: assert failed (over.goose:4)
  at f (over.goose:4)
  at f (over.goose:9)
  at main (over.goose:14)""", []),
    ("rec", 0, 1, """\
goose runtime error: integer overflow (debug): 3037000500 * 3037000500 at i64 (rec.goose:6)
  at down (rec.goose:6)
  at down (rec.goose:8)
  at down (rec.goose:8)
  at down (rec.goose:8)
  at main (rec.goose:12)""", []),
    ("crash", None, 255, """\
goose runtime error: invalid memory access
  at crash_store (crash.h:3)
  at poke (crash.goose:8)
  at main (crash.goose:13)""", ["--include", "crash.h"]),
    ("overflow", 1, 1, "goose runtime error: native call stack overflow", []),
]


def check_run_backtraces(exe, base):
    """Runs each case with and without -g; returns how many ran, or 0 where
    there are no backtraces (Windows). Raises RuntimeError on a mismatch."""
    if os.name == "nt":
        return 0
    exe = Path(exe).resolve()
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="run-backtraces-", dir=base) as tmp:
        root = Path(tmp)
        for name, text in PROGRAMS.items():
            (root / name).write_text(text)

        def run(name, opts, debug):
            args = [str(exe), "run"] + (["-g"] if debug else []) + opts + [name + ".goose"]
            return subprocess.run(args, cwd=root, capture_output=True, text=True, timeout=120)

        problems = []
        for name, plain_status, debug_status, want, opts in CASES:
            plain = run(name, opts, False)
            debug = run(name, opts, True)
            if plain_status is None:
                if plain.returncode >= 0 and plain.returncode < 128:
                    problems.append(f"{name}: without -g, status {plain.returncode} "
                                    "where a signal should have ended it")
            elif plain.returncode != plain_status:
                problems.append(f"{name}: without -g, status {plain.returncode}, "
                                f"expected {plain_status}")
            if any(line.startswith("  at ") for line in plain.stderr.splitlines()):
                problems.append(f"{name}: frames without -g:\n{plain.stderr}")
            if plain_status == 1 and (plain.stderr.splitlines()[:1] !=
                                      debug.stderr.splitlines()[:1]):
                problems.append(f"{name}: the first line differs under -g:\n"
                                f"{plain.stderr}---\n{debug.stderr}")
            if debug.returncode != debug_status:
                problems.append(f"{name}: with -g, status {debug.returncode}, "
                                f"expected {debug_status}")
            if debug.stderr.rstrip("\n") != want:
                problems.append(f"{name}: with -g, stderr\n{debug.stderr}---\nexpected\n{want}")
        if problems:
            raise RuntimeError("\n".join(problems))
    return len(CASES)
