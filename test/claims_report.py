"""The claims report (`goose claims`, docs/design/llm_frontier.md §3.6): per
function, how many of its bounds checks were removed, the statements whose
facts the proofs went through (a for loop's bounds, an assert, an if
condition, declarations, what every call site passes) with how many checks
each served, and each kept check with why. It goes to stdout; a checkfree
function that keeps a check is still the error it is under goose check, after
the report. The exact report below is for -O0, so each function is judged
as itself and the reasons are those of its own body.

A reason that is left out changes no judgement and no exact report but its
own, so nothing above would notice one. The deletion check does: where a
function loses a line and a check that was removed then stays, the proof
needed that line, and the report has to name it. Run by hand, it takes any
files:

    python3 test/claims_report.py --exe build/goose --deletions file.goose...
"""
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
    the condition at line 17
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
    the condition at line 2
    the join after the condition at line 4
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

# A global's reasons are read in another function than they were recorded in:
# the limited array is set's, and get's own is not.
GLOBAL = """\
var g = 0;

fn set(small: i64[..10]&) { g = small.len + 1; }

fn get(other: i64[>..]&) -> i64 {
    if g >= other.len { return 0; }
    other[g]
}

fn main() {
    var s: i64[..10] = [];
    var o: i64[>..] = [];
    for i in 20 { o.push(i); }
    set(s);
    print(get(o));
}
"""

GLOBAL_BY = """\
get (global.goose:5)
  1 of 1 bounds check removed
  by:
    the capacity of small in set
    g >= 0 at every write
    the condition at line 6
"""

# An invariant is named with its offset, and an operand by what it needs: the
# mask is 7, whatever is known of n.
OFFSET = """\
fn past(a: i64[>..]&, n: i64) {
    let i = a.len + 1;
    defer { if i >= 2 { print(a[i - 2]); } }
}

fn mask(a: i64[>..]&, n: i64) -> i64 {
    if a.len < 8 { return 0; }
    if n < -100 { return 0; }
    a[7 & (n as i8 as i64)]
}

fn main() {
    var a: i64[>..] = [];
    for i in 20 { if i != 30 { a.push(i); } }
    past(a, 1);
    print(mask(a, a[3]));
}
"""

OFFSET_BY = """\
past (offset.goose:1)
  1 of 1 bounds check removed
  by:
    i <= a.len + 1 at every write
    the condition at line 3
mask (offset.goose:6)
  1 of 1 bounds check removed
  by:
    the condition at line 7
    (7 & ((n as i8) as i64)) at line 9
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


# clamp's two ifs are inlined at the call, where there is no if to name.
INLINED = """\
import std;

fn at(a: i64[>..]&, k: i64) -> i64 {
    if a.len < 1 { return 0; }
    a[clamp(k, 0, a.len - 1)]
}

fn main() {
    var a: i64[>..] = [];
    for i in 9 { if i != 4 { a.push(i); } }
    print(at(a, a[2]));
}
"""

INLINED_BY = """\
at (inlined.goose:3)
  1 of 1 bounds check removed
  by:
    the condition at line 4
    the call at line 5 passing (a.len - 1) as hi
    the condition at line 5
    the join after the condition at line 5
"""

# Files to one compiler process (--multi-test).
BATCH = 48


def run_each(exe, args, files):
    """(exit code, stdout, stderr) of `goose args file` for each of files, in
    as few processes as BATCH allows."""
    from run_tests import split_multi
    results = []
    for i in range(0, len(files), BATCH):
        chunk = files[i:i + BATCH]
        code, out, err = tc.run_capture([exe, *args, "--multi-test", *chunk])
        outs, errs = split_multi(out, chunk)[0], split_multi(err, chunk)[0]
        if len(outs) != len(chunk) or len(errs) != len(chunk):
            raise RuntimeError(f"claims: goose {' '.join(args)} (exit {code}) ended at "
                               f"{chunk[min(len(outs), len(errs))]}:\n{err[-2000:]}")
        results += [(c, o, e) for (c, o), (_, e) in zip(outs, errs)]
    return results


def line_outcomes(err, file):
    """{line: (checks removed, checks kept)} from goose check --bce-lines."""
    return {int(line): (int(removed), int(kept)) for line, removed, kept in
            re.findall(rf"^bce-line: {re.escape(str(file))}:(\d+): (\d+) elided, (\d+) kept$",
                       err, re.M)}


def named_lines(report):
    """{a function's first line: the lines of its own its reasons name}. One in
    another function says which, as `line 3 in main`."""
    functions = {}
    for line in report.splitlines():
        if head := re.match(r"\S.* \(.*:(\d+)\)(?:: checkfree)?$", line):
            lines = functions.setdefault(int(head[1]), set())
        elif functions and line.startswith("    "):
            lines.update(int(n) for n in re.findall(r"\bline (\d+)\b(?! in )", line))
    return functions


def check_deletions(exe, opt, file, tmp):
    """Deletes each one-line statement of file in turn. Raises RuntimeError
    where a removed check of the same function then stays and the report of the
    whole file does not name the line; otherwise returns {a function's first
    line: the lines of it whose deletion kept a check}, for the functions with
    a removed check. A line that only leaves (return, break, abort, exit) is
    named by the condition it is under, and a deletion that does not compile
    says nothing. A checkfree function is judged as a plain one: what is an
    error there is what this looks for."""
    lines = re.sub(r"^((?:export \"\w+\" )?(?:\w+ )*)checkfree (?=.*\bfn )", r"\1",
                   file.read_text(encoding="utf-8"), flags=re.M).split("\n")
    file = tmp / file.name
    tc.write_text(file, "\n".join(lines))
    (code, report, err), = run_each(exe, ["claims", opt], [file])
    if code != 0:
        raise RuntimeError(f"claims: {file.name} {opt} (exit {code}), copied to a directory of "
                           f"its own, printed:\n{report}{err}")
    reasons = named_lines(report)
    starts = [n for n, line in enumerate(lines, 1)
              if re.match(r"(?:export \"\w+\" )?(?:\w+ )*fn ", line)]

    def function(n):
        return max((s for s in starts if s <= n), default=0)

    (code, _, err), = run_each(exe, ["check", opt, "--bce-lines"], [file])
    if code != 0:
        raise RuntimeError(f"claims: goose check {file.name} {opt} (exit {code}) printed:\n{err}")
    before = {n: outcome for n, outcome in line_outcomes(err, file).items() if outcome[0]}
    needed = {function(n): set() for n in before}
    cuts = []
    for n, line in enumerate(lines, 1):
        if (not line.strip() or line.count("{") != line.count("}") or
                re.match(r"\s*(?://|\}|return\b|break\b|continue\b|abort\b|exit\b)|.*\bfn ", line)):
            continue
        cut = tmp / f"{file.stem}_{n}.goose"
        tc.write_text(cut, "\n".join(lines[:n - 1] + [""] + lines[n:]))
        cuts.append((n, cut))
    for (n, cut), (code, _, err) in zip(cuts, run_each(exe, ["check", opt, "--bce-lines"],
                                                       [cut for _, cut in cuts])):
        if code != 0:
            continue
        for check, (_, kept) in line_outcomes(err, cut).items():
            if (check not in before or kept <= before[check][1] or check == n or
                    function(check) != function(n)):
                continue
            needed[function(check)].add(n)
            if n not in reasons.get(function(check), ()):
                raise RuntimeError(f"claims: {file.name} {opt}: without line {n} "
                                   f"(`{lines[n - 1].strip()}`) the check at line {check} stays, "
                                   f"and the report does not name it:\n{report}")
    return needed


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
                                           ("own", OWN, OWN_BY, ["-O0"]),
                                           ("own", OWN, OWN_BY, ["-O2"]),
                                           ("derived", DERIVED, DERIVED_BY, ["-O0"]),
                                           ("inlined", INLINED, INLINED_BY, ["-O2"]),
                                           ("global", GLOBAL, GLOBAL_BY, ["-O0"]),
                                           ("offset", OFFSET, OFFSET_BY, ["-O0"])):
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
        # Every line a check needs is named. Each function of these fixtures
        # but main is there for a check that needs some.
        needed = 0
        for name in ("values", "lengths", "writes"):
            f = HERE / "optimizer" / f"claims_{name}.goose"
            counts = check_deletions(exe, "-O0", f, root)
            text = f.read_text(encoding="utf-8").split("\n")
            for n, line in enumerate(text, 1):
                if re.match(r"fn (?!main\b)", line) and not counts.get(n):
                    raise RuntimeError(f"claims: {f.name}: no line of `{line}` decides a check")
            needed += sum(len(cuts) for cuts in counts.values())
    # Only claims builds the reasons and asserts that every fact has one, so
    # it runs over what the pass is tested on too.
    fixtures = sorted(HERE.glob("*/bce*.goose"))
    for opt in ("-O0", "-O2"):
        for f, (code, out, err) in zip(fixtures, run_each(exe, ["claims", opt], fixtures)):
            if code != 0 or not out.endswith(" bounds checks removed\n"):
                raise RuntimeError(f"claims: {f.name} {opt} (exit {code}) printed:\n{out}{err}")
    return len(fixtures), needed


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", help="the goose compiler to test")
    ap.add_argument("--opt", default="-O0", help="the level --deletions judges at (-O0)")
    ap.add_argument("--deletions", nargs="+", type=Path, metavar="file",
                    help="check that the report of each file names every line a check needs")
    args = ap.parse_args()
    exe = tc.find_goose(args.exe)
    os.environ["GOOSE_HOME"] = str(tc.REPO_ROOT / "build" / "goose-home")
    if args.deletions:
        for f in args.deletions:
            with tempfile.TemporaryDirectory(prefix="claims-") as tmp:
                try:
                    counts = check_deletions(exe, args.opt, f.resolve(), Path(tmp).resolve())
                except RuntimeError as e:
                    sys.exit(str(e))
                n = sum(len(cuts) for cuts in counts.values())
            print(f"{f}: {n} deletions kept a check, and the report names every one")
        sys.exit(0)
    n, needed = check_claims_report(exe, tc.REPO_ROOT / "build" / "gen")
    print(f"goose claims passed on the report checks, {needed} deletions and {n} fixtures")
