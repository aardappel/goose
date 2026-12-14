"""The claims report (`goose claims`, docs/design/llm_frontier.md §3.6): per
function, how many of its bounds checks were removed, the statements whose
facts the proofs went through (a for loop's bounds, an assert, an if
condition, declarations, what every call site passes) with how many checks
each served, and each kept check with why. It goes to stdout; a checkfree
function that keeps a check is still the error it is under goose check, after
the report. The exact report below is for -O0, so each function is judged
as itself and the reasons are those of its own body."""
import argparse
import os
import re
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
if __name__ == "__main__":
    sys.path.insert(0, str(HERE.parent / "scripts"))
import toolchain as tc

SOURCE = """\
fn sum(a: i64[>..]&) -> i64 {
    var s = 0;
    for i in a.len { s += a[i]; }
    s
}

fn pick(a: i64[>..]&, k: i64) -> i64 {
    assert(k >= 0 && k < a.len);
    a[k]
}

fn guess(a: i64[>..]&, k: i64) -> i64 {
    a[k]
}

checkfree fn window(a: i64[>..]&, lo: i64) -> i64 {
    if lo < 0 || lo > a.len - 4 { return 0; }
    var s = 0;
    for v in a[lo..lo + 4] { s += v; }
    s
}

fn main() {
    var a: i64[>..] = [];
    for i in 100 { a.push(i); }
    print(sum(a));
    print(pick(a, a[5]));
    print(guess(a, a[3]));
    print(window(a, a[10]));
}
"""

EXPECTED = """\
sum (claims.goose:1)
  1 of 1 bounds check removed
  by:
    the for loop at line 3
pick (claims.goose:7)
  1 of 1 bounds check removed
  by:
    the assert at line 8
guess (claims.goose:12)
  0 of 1 bounds check removed
  kept at line 13: a[k]: nothing shows k >= 0
window (claims.goose:16): checkfree
  1 of 1 bounds check removed
  by:
    the if condition at line 17
main (claims.goose:23)
  3 of 3 bounds checks removed
  by:
    the declaration of a at line 24 (3)
    the for loop at line 25 (3)
    a.push(i) at line 25 (3)
6 of 7 bounds checks removed
"""

# A bound a join makes rests on the condition before it and on both
# branches: without line 2, a[j] is kept.
JOIN = """\
fn guarded(a: i64[>..]&, c: bool) -> i64 {
    if a.len < 10 { return 0; }
    var j = 0;
    if c {
        j = 3;
    } else {
        j = 4;
    }
    a[j]
}

fn main() {
    var a: i64[>..] = [];
    for i in 20 { a.push(i); }
    print(guarded(a, a[0] == 0));
}
"""

JOIN_BY = """\
guarded (join.goose:1)
  1 of 1 bounds check removed
  by:
    the if condition at line 2
    the join after the if at line 4
    the assignment at line 5
    the assignment at line 7
"""

# The assert settles a[k] whatever the call site passes, so it is the
# reason, at -O0 and inlined at -O2, though the call site's k == 5 is
# tighter.
OWN = """\
fn pick(a: i64[>..]&, k: i64) -> i64 {
    assert(k >= 0 && k < a.len);
    a[k]
}

fn main() {
    var a: i64[>..] = [];
    for i in 100 { a.push(i); }
    print(pick(a, 5));
}
"""

OWN_BY = """\
pick (own.goose:1)
  1 of 1 bounds check removed
  by:
    the assert at line 2
"""

# An interval an expression computes rests on its operands' bounds: the
# outer loop's too.
DERIVED = """\
let W = 64;

fn blur(src: u8[>..]&) -> i64 {
    var t = 0;
    for y in 1..W - 1 {
        for x in 1..W - 1 {
            let i = y * W + x;
            t += src[i - W] + src[i + W];
        }
    }
    t
}

fn main() {
    var a: u8[>..] = [];
    for i in W * W { a.push(0); }
    print(blur(a));
}
"""

DERIVED_BY = """\
blur (derived.goose:3)
  2 of 2 bounds checks removed
  by:
    what every call site passes (2)
    the for loop at line 5 (2)
    the for loop at line 6 (2)
    the declaration of i at line 7 (2)
"""

SPECIALIZATIONS = """\
fn get<T>(a: T[>..]&, k: i64) -> T {
    a[k]
}

fn main() {
    var a: i64[>..] = [];
    var f: f64[>..] = [];
    for i in 20 { a.push(i); f.push(0.0); }
    print(get(a, 3), get(f, a[19]));
}
"""


def bounds_fixtures():
    """The bounds-check regressions and other positive fixtures with index
    types, narrow integers or limited arrays."""
    bounds = re.compile(r"//\s*bce:|\b[iu](?:8|16|32)\b|\bu64\s+(?:in|upto)\b|\[\s*\.\.(?!\s*\])")
    for f in sorted(HERE.glob("*/*.goose")):
        if f.parent.name in ("errors", "errors_tc", "lsp") or f.name == "lexer_tokens.goose":
            continue
        if f.parent.name == "goose_in_goose" and f.name != "main.goose":
            continue
        text = f.read_text(encoding="utf-8")
        if text.startswith(("// parse-only", "// xfail:")) or re.search(r"^// error:", text, re.M):
            continue
        if f.stem.startswith("bce") or bounds.search(text):
            yield f


def check_claims_report(exe, base):
    """Raises RuntimeError on a failure."""
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="claims-", dir=base) as tmp:
        root = Path(tmp)
        tc.write_text(root / "claims.goose", SOURCE)
        code, out, err = tc.run_capture([exe, "claims", "-O0", "claims.goose"], cwd=root)
        if code != 0 or out != EXPECTED:
            raise RuntimeError(f"claims: goose claims -O0 (exit {code}) printed:\n{out}{err}\n"
                               f"not:\n{EXPECTED}")
        # At the default level the functions are inlined into main, whose
        # facts then prove them; every check is still accounted for.
        code, out, err = tc.run_capture([exe, "claims", "claims.goose"], cwd=root)
        if code != 0 or not out.endswith(" of 7 bounds checks removed\n"):
            raise RuntimeError(f"claims: goose claims (exit {code}) printed:\n{out}{err}")
        # What a proof rests on: a join's branches, the function's own
        # assert, an interval's operands.
        for name, source, expect, opts in (("join", JOIN, JOIN_BY, []),
                                           ("own", OWN, OWN_BY, []),
                                           ("own", OWN, OWN_BY, ["-O2"]),
                                           ("derived", DERIVED, DERIVED_BY, ["-O0"])):
            tc.write_text(root / f"{name}.goose", source)
            code, out, err = tc.run_capture([exe, "claims", *opts, f"{name}.goose"], cwd=root)
            if code != 0 or not out.startswith(expect):
                raise RuntimeError(f"claims: {name} {' '.join(opts)} (exit {code}) printed:\n"
                                   f"{out}{err}\nwhere it should start:\n{expect}")
        # Under --diagnostics json stdout is the JSON's, and the report goes
        # to stderr.
        code, out, err = tc.run_capture([exe, "claims", "--diagnostics", "json", "join.goose"],
                                        cwd=root)
        if code != 0 or not out.lstrip().startswith("[") or JOIN_BY not in err:
            raise RuntimeError(f"claims: --diagnostics json (exit {code}) printed:\n{out}{err}")
        # The first copy removed a[3]. The second kept a[k], so both the
        # text and the reason must come from the second copy.
        tc.write_text(root / "get.goose", SPECIALIZATIONS)
        code, out, err = tc.run_capture([exe, "claims", "-O2", "get.goose"], cwd=root)
        if code != 0 or "  kept at line 2: a[k]: nothing shows k >= 0\n" not in out:
            raise RuntimeError(f"claims: get (exit {code}) printed:\n{out}{err}")
        # A checkfree function that keeps a check: the report, then the error.
        tc.write_text(root / "kept.goose", SOURCE.replace("lo > a.len - 4", "lo > a.len"))
        code, out, err = tc.run_capture([exe, "claims", "-O0", "kept.goose"], cwd=root)
        if (code == 0 or "window (kept.goose:16): checkfree\n  0 of 1 bounds check removed\n"
                not in out or "checkfree fn window keeps a bounds check" not in err):
            raise RuntimeError(f"claims: a checkfree function's kept check (exit {code}):\n"
                               f"{out}{err}")
        # The report is the bounds-check pass's, which --no-bce turns off.
        code, out, err = tc.run_capture([exe, "claims", "--no-bce", "claims.goose"], cwd=root)
        if code == 0 or "--no-bce" not in err:
            raise RuntimeError(f"claims: --no-bce was accepted (exit {code}):\n{out}{err}")
    # Only claims builds the reasons and checks that every edge has one.
    fixtures = list(bounds_fixtures())
    for f in fixtures:
        for opt in ("-O0", "-O2"):
            code, out, err = tc.run_capture([exe, "claims", opt, f])
            if code != 0 or not out.endswith(" bounds checks removed\n"):
                raise RuntimeError(f"claims: {f.name} {opt} (exit {code}) printed:\n{out}{err}")
    return len(fixtures)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", help="the goose compiler to test")
    exe = tc.find_goose(ap.parse_args().exe)
    os.environ["GOOSE_HOME"] = str(tc.REPO_ROOT / "build" / "goose-home")
    n = check_claims_report(exe, tc.REPO_ROOT / "build" / "gen")
    print(f"goose claims passed on the report checks and {n} fixtures")
