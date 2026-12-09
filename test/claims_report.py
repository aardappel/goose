"""The claims report (`goose claims`, docs/design/llm_frontier.md §3.6): per
function, how many of its bounds checks were removed, the statements whose
facts the proofs went through (a for loop's bounds, an assert, an if
condition, declarations, what every call site passes) with how many checks
each served, and each kept check with why. It goes to stdout; a checkfree
function that keeps a check is still the error it is under goose check, after
the report. Compiled at -O0 here, so each function is judged as itself rather
than inlined into main, and the reasons are those of its own body."""
import tempfile
from pathlib import Path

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
6 of 7 bounds checks removed
"""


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
