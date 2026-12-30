"""Operand order against its reference: programs that do two things in one
expression, assignment or loop path, and the same two things as statements of
their own, one after the other, must behave the same (spec §2): the same
output, and where a check fails, the same message for the same operand.

Each case takes a left and a right operand and a construct that has both. The
operands read, fail a check, or write what the other one reads: a variable, an
element, an array's length, an index, a reference or a slice. The reference is
the construct written out with a `let` for each operand, in order.

A read that a check should have come before is what most of them look for: the
bounds check pass (bce.h) leaves out the second check of an index because the
first one has passed, so the generated C must have run that one by then
(implementation.md §3.15). The far index makes such a read end the process.

Run on its own for every case, or the ones whose names hold a text:

    python test/operand_order.py --exe build/goose --all [--flags="-O0 --no-bce"]
    python test/operand_order.py --exe build/goose --match add-bad-

which prints the cases that differ and keeps their sources."""
import argparse
import itertools
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import NamedTuple

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "scripts"))
import toolchain as tc  # noqa: E402

FAR = 1000000000000

DECLS = """\
struct P { v: i64, u: i64 }
struct H { k: i64 }
var nodes: i64[>..] = [10, 20, 30];
type Id = u32 in nodes;
type End = u32 upto nodes;
fn say(n: i64) -> i64 { print("say"); return n; }
fn two(l: i64, r: i64) -> i64 { return l * 100 + r; }
fn arrays(l: i64[3], r: i64[3]) -> i64 { return l[0] * 100 + r[0]; }
fn structs(l: P, r: P) -> i64 { return l.v * 100 + r.v; }
fn slices(l: const i64[:], r: const i64[:]) -> i64 {
    var t = l.len * 1000 + r.len;
    for y in l { t = t * 10 + y; }
    for y in r { t = t * 10 + y; }
    return t;
}
"""
# i is far past every array, z is 0 and g holds [1, 2, 3], none of which the
# compiler knows: it refuses a check that can only fail.
STATE = """\
var x = 5; var y = 6; var k = 1; var z = 1; var i = 1;
var a = [0, 1, 2]; var b = [3, 4, 2]; var w = [[1, 2, 3], [4, 5, 6]];
var p = P { 8, 1 }; var q = P { 9, 1 }; var ps = [P { 1, 2 }, P { 3, 4 }];
var h = H { 1 }; var g: i64[>..<] = [];
"""
SETUP = f"""\
for t in 3 {{
    z -= if t == 0 {{ 1 }} else {{ 0 }};
    i += if t == 0 {{ {FAR} }} else {{ 0 }};
}}
for t in 3 + z {{ g.push(t + 1); }}
var rx .= x; var rk .= k; var rp .= p; var ra .= a; var s = a[..];
"""
RESULT = """\
print(o); print(x, " ", y, " ", k, " ", i, " ", h.k); print(a); print(b); print(w);
print(p, " ", q); print(ps); print(g);
"""
# The operands that are calls write globals, so their programs hold STATE there.
CALLS = {
    "setx()": "fn setx() -> i64 { x = 50; return 1; }",
    "setk()": "fn setk() -> i64 { k = 2; return 1; }",
    "far()": f"fn far() -> i64 {{ k = {FAR}; return 1; }}",
    "seta()": "fn seta() -> i64 { a[1] = 2; return 1; }",
    "grow()": "fn grow() -> i64 { g.push(9); return 1; }",
    "shrink()": "fn shrink() -> i64 { g.pop(); return 1; }",
    "newa()": "fn newa() -> i64[3] { a[0] = 70; return b; }",
    "newp()": "fn newp() -> P { p.v = 40; return q; }",
}

INTS = {
    # Reads.
    "lit": "7", "var": "x", "ref": "rx", "field": "p.v", "rfield": "rp.v", "len": "g.len",
    "strlen": '"abc".len', "ld": "a[k]", "lds": "s[k]", "ldg": "g[k]", "ldn": "a[a[k]]",
    "ldr": "a[rk]", "ldp": "ps[k].v", "ldh": "a[h.k]", "neg": "(-x)", "cast": "(i as i32 as i64)",
    # Checks, that fail and that do not.
    "bad": "a[i]", "bads": "s[i]", "badg": "g[i]", "badn": "s[s[i]]", "dep": "s[a[i]]",
    "div": "x / k", "div0": "x / z", "mod": "x % k", "mod0": "x % z", "divk": "x % (i - 8)",
    "conv": "((i as Id) as i64)", "convk": "((k as Id) as i64)", "end": "((i as End) as i64)",
    "slen": "s[k..].len", "sbad": "s[i..].len",
    # Writes.
    "say": "say(1)", "setx": "setx()", "setk": "setk()", "seta": "seta()", "grow": "grow()",
    "shrink": "shrink()", "far": "far()",
    "bx": "({ x = 50; 1 })", "bk": "({ k = 2; 1 })", "bfar": "({ k = i; 1 })",
    "brfar": f"({{ rk = {FAR}; 1 }})", "bhfar": f"({{ h.k = {FAR}; 1 }})", "bi": "({ i = 0; 1 })",
    "ba": "({ a[1] = 2; 1 })", "bg": "({ g.push(9); 1 })", "bpop": "({ g.pop(); 1 })",
    "brx": "({ rx .= y; 1 })", "brp": "({ rp .= q; 1 })", "bs": "({ s = b[..]; 1 })",
    "bp": "({ p.v = 40; 1 })", "bif": "(if x > 0 { x } else { 0 })",
}
TWO = "let l: i64 = {L}; let r: i64 = {R}; "
INT_CONSTRUCTS = {
    "add": ("let o = {L} + {R};", TWO + "let o = l + r;"),
    "lt": ("let o = {L} < {R};", TWO + "let o = l < r;"),
    "eq": ("let o = {L} == {R};", TWO + "let o = l == r;"),
    "quot": ("let o = {L} / {R};", TWO + "let o = l / r;"),
    "call": ("let o = two({L}, {R});", TWO + "let o = two(l, r);"),
    "index": ("let o = w[{L}][{R}];",
              "let l: i64 = {L}; let row = w[l][..]; let r: i64 = {R}; let o = row[r];"),
    "slice": ("let o = s[{L}..{R}].len;",
              "let v = s; let l: i64 = {L}; let r: i64 = {R}; let o = v[l..r].len;"),
    "store": ("a[{L}] = {R}; let o = 0;",
              "let l: i64 = {L}; let d .= a[l]; let r: i64 = {R}; d = r; let o = 0;"),
    "stores": ("s[{L}] = {R}; let o = 0;",
               "let v = s; let l: i64 = {L}; let d .= v[l]; let r: i64 = {R}; d = r; let o = 0;"),
    "store2": ("w[{L}][{R}] = 5; let o = 0;",
               "let l: i64 = {L}; let row = w[l][..]; let r: i64 = {R}; let d .= row[r]; d = 5; "
               "let o = 0;"),
    "update": ("a[{L}] += {R}; let o = 0;",
               "let l: i64 = {L}; let d .= a[l]; let e = d; let r: i64 = {R}; d = e + r; "
               "let o = 0;"),
    "array": ("let t = [{L}, {R}]; let o = t[0] * 100 + t[1];", TWO + "let o = l * 100 + r;"),
    "scaled": ("let t = [{L}, 1] * [2, {R}]; let o = t[0] * 100 + t[1];",
               TWO + "let o = l * 200 + r;"),
    "struct": ("let t = P { v: {L}, u: {R} }; let o = t.v * 100 + t.u;",
               TWO + "let o = l * 100 + r;"),
    "both": ("let o = if {L} >= 0 && {R} > 0 { a[k] } else { 3 };",
             "var o = 3; let l: i64 = {L}; "
             "if l >= 0 { let r: i64 = {R}; if r > 0 { o = a[k]; } }"),
    "for": ("var o = 0; for t in w[{L}][{R}..] { o += t; }",
            "var o = 0; let l: i64 = {L}; let row = w[l][..]; let r: i64 = {R}; "
            "let v = row[r..]; for t in v { o += t; }"),
}
# Stores to a place that takes no index, or a known one: {L} is the place.
PLACES = ("x", "p.v", "rp.v", "rx", "s[k]", "a[k]", "g[k]", "ps[k].v", "a[a[k]]", "w[k][k]")
PLACE_CONSTRUCTS = {
    "set": ("{L} = {R}; let o = 0;", "let d .= {L}; let r: i64 = {R}; d = r; let o = 0;"),
    "inc": ("{L} += {R}; let o = 0;",
            "let d .= {L}; let e = d; let r: i64 = {R}; d = e + r; let o = 0;"),
}

ARRAYS = {
    "a": "a", "b": "b", "row": "w[k]", "bad": "w[i]", "rown": "w[a[k]]", "dep": "w[a[i]]",
    "lit": "[7, 8, 9]", "litbad": "[7, a[i], 9]", "litdiv": "[7, x / z, 9]", "ref": "ra",
    "seta": "({ a[0] = 70; b })", "all": "({ a = b; b })", "setk": "({ k = 0; b })",
    "setw": "({ w[1][0] = 70; b })", "rebind": "({ ra .= b; b })", "call": "newa()",
    "if": "(if x > 0 { a } else { b })",
}
STRUCTS = {
    "p": "p", "q": "q", "ref": "rp", "bad": "ps[i]", "elem": "ps[k]", "dep": "ps[a[i]]",
    "lit": "P { 7, 7 }", "litbad": "P { a[i], 7 }", "setp": "({ p.v = 40; q })",
    "all": "({ p = q; q })", "rebind": "({ rp .= q; q })", "setk": "({ k = 0; q })",
    "call": "newp()",
}
SLICES = {
    "s": "s", "whole": "a[..]", "from": "a[k..]", "bad": "a[i..]", "grown": "g[..]",
    "row": "w[k][..]", "rowbad": "w[i][..]", "dep": "w[a[i]][..]", "seta": "({ a[0] = 70; s })",
    "rebind": "({ s = b[..]; s })", "setg": "({ g[0] = 70; s })", "setk": "({ k = 0; s })",
    "grow": "({ g.push(4); s })",
}


class Case(NamedTuple):
    name: str
    one: str    # The two operands in one construct.
    ref: str    # The same, a statement each.

    def program(self, body):
        calls = [f for c, f in CALLS.items() if c in self.one]
        if calls:
            return (DECLS + STATE + "\n".join(calls) + "\nfn main() {\n" + SETUP + body + "\n" +
                    RESULT + "}\n")
        return DECLS + "fn main() {\n" + STATE + SETUP + body + "\n" + RESULT + "}\n"


def fill(template, l, r):
    """The template with its operands, each on a line of its own that says
    which one it is (behavior)."""
    return template.replace("{L}", f"\n{l} // left\n").replace("{R}", f"\n{r} // right\n")


def typed_cases(kind, ops, ty, constructs):
    pre = f"let l: {ty} = {{L}}; let r: {ty} = {{R}}; "
    infix = {"eq": "==", "add": "+", "mul": "*"}
    for (ln, l), (rn, r), c in itertools.product(ops.items(), ops.items(), constructs):
        if op := infix.get(c):
            one, ref = f"let o = {{L}} {op} {{R}};", pre + f"let o = l {op} r;"
        elif c == "call":
            one, ref = f"let o = {kind}({{L}}, {{R}});", pre + f"let o = {kind}(l, r);"
        elif "(" in l or l[0] in "[P":
            continue    # Not a place to store to.
        elif c == "set":
            one = "{L} = {R}; let o = 0;"
            ref = f"let d .= {{L}}; let r: {ty} = {{R}}; d = r; let o = 0;"
        else:
            one = "{L} += {R}; let o = 0;"
            ref = (f"let d .= {{L}}; let e: {ty} = d; let r: {ty} = {{R}}; d = e + r; "
                   "let o = 0;")
        yield Case(f"{kind}_{c}-{ln}-{rn}", fill(one, l, r), fill(ref, l, r))


def cases():
    """Every case, in a fixed order."""
    def paren(e):   # Operators of an operand's own must not regroup.
        return f"({e})" if e[0] != "(" and any(o in e for o in "/%") else e
    for (c, (one, ref)), (ln, l), (rn, r) in itertools.product(INT_CONSTRUCTS.items(),
                                                              INTS.items(), INTS.items()):
        yield Case(f"{c}-{ln}-{rn}", fill(one, paren(l), paren(r)), fill(ref, l, r))
    for (c, (one, ref)), place, (rn, r) in itertools.product(PLACE_CONSTRUCTS.items(), PLACES,
                                                            INTS.items()):
        yield Case(f"{c}-{re.sub(r'[^a-z]+', '_', place)}-{rn}", fill(one, place, r),
                   fill(ref, place, r))
    yield from typed_cases("arrays", ARRAYS, "i64[3]", ("eq", "add", "mul", "call", "set", "inc"))
    yield from typed_cases("structs", STRUCTS, "P", ("eq", "add", "call", "set", "inc"))
    yield from typed_cases("slices", SLICES, "const i64[:]", ("eq", "call"))


def suite_cases():
    """What the test suite runs: every construct with a left operand that fails
    each kind of check, before a right one that relies on it or fails too, and
    with a left operand that reads what the right one writes."""
    checks = {"bad", "badn", "div0", "mod0", "conv", "end"}
    after = {"dep", "bads", "div0", "say"}
    reads = {("var", "setx"), ("ld", "bk"), ("ld", "bfar"), ("ldr", "brfar"), ("ldh", "bhfar"),
             ("ldn", "ba"), ("lds", "bs"), ("rfield", "brp"), ("field", "bp"), ("len", "bpop")}
    whole = {("a", "seta"), ("row", "setw"), ("ref", "rebind"), ("p", "setp")}
    for c in cases():
        kind, l, r = c.name.rsplit("-", 2)
        if kind in INT_CONSTRUCTS:
            keep = l in checks and r in after or (l, r) in reads
        elif kind in PLACE_CONSTRUCTS:
            keep = r in ("bad", "bfar", "bhfar", "bs", "brp", "brx")
        else:
            keep = (l in ("bad", "dep", "litdiv") and r in ("dep", "litbad", "seta", "setp") or
                    (l, r) in whole)
        if keep:
            yield c


def behavior(exe, flags, source):
    """The exit code, the output, and of a failed check the message and the
    operand whose line it names, for the lines differ between two programs."""
    r = subprocess.run([str(exe), "run", *flags, source.name], cwd=source.parent,
                       capture_output=True, text=True, errors="replace", timeout=600)
    failed = next((l for l in r.stderr.splitlines() if "error" in l), "") if r.returncode else ""
    if at := re.search(r" *\(\S+:(\d+)\)", failed):
        line = source.read_text(encoding="utf-8").splitlines()[int(at.group(1)) - 1]
        side = next((s for s in ("left", "right") if line.endswith(f"// {s}")), "neither")
        failed = failed.replace(at.group(), f", {side} operand")
    return r.returncode, r.stdout, failed


def check_case(exe, modes, case, root):
    """None when the case behaves as its reference in every mode; "" when the
    compiler refuses either of them (one shrinks an array that the other form
    borrows), which leaves nothing to compare; else what differs."""
    one, ref = root / f"{case.name}.goose", root / f"{case.name}.ref.goose"
    tc.write_text(one, case.program(case.one))
    tc.write_text(ref, case.program(case.ref))
    for flags in modes:
        a, b = behavior(exe, flags, one), behavior(exe, flags, ref)
        if any(re.match(r"\S+\.goose:\d+: error: ", x[2]) for x in (a, b)):
            one.unlink()
            ref.unlink()
            return ""
        # A run that fails says so itself: anything else, the same twice, is
        # no agreement.
        if a != b or a[0] != 0 and not (a[0] == 1 and "runtime error" in a[2]):
            return (f"{case.name} at {' '.join(flags)}: `{' '.join(case.one.split())}`\n"
                    f"  exit {a[0]} {a[2] or a[1].splitlines()[:2]}\n"
                    f"  exit {b[0]} {b[2] or b[1].splitlines()[:2]} (one at a time)")
    one.unlink()
    ref.unlink()
    return None


def check_operand_order(exe, base, chosen=None, modes=(("-O0",), ("-O2",)), jobs=8):
    """Raises RuntimeError naming the cases that differ from their references;
    returns how many ran, and how many the compiler refused. Of the suite's
    cases (the default) it may refuse none."""
    exe = Path(exe).resolve()
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix="operand-order-", dir=base))
    suite = chosen is None
    chosen = list(suite_cases() if suite else chosen)
    with ThreadPoolExecutor(jobs) as pool:
        got = list(pool.map(lambda c: check_case(exe, modes, c, root), chosen))
    bad = [m or f"{c.name}: refused by the compiler" for c, m in zip(chosen, got)
           if m or suite and m == ""]
    if bad:
        raise RuntimeError(f"{len(bad)} of {len(chosen)} cases (kept in {root}):\n" +
                           "\n".join(bad[:20]))
    shutil.rmtree(root, ignore_errors=True)
    refused = got.count("")
    return len(chosen) - refused, refused


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--exe", default=str(HERE.parent / "build" / ("goose" + tc.EXE_SUFFIX)))
    ap.add_argument("--all", action="store_true", help="every case, not the suite's")
    ap.add_argument("--match", help="the cases, of all, whose names hold this text")
    ap.add_argument("--flags", action="append", metavar="FLAGS",
                    help="a mode to run in, as \"-O0 --no-bce\" (default: -O0, then -O2)")
    ap.add_argument("-j", "--jobs", type=int, default=8)
    args = ap.parse_args()
    chosen = None
    if args.all or args.match:
        chosen = [c for c in cases() if not args.match or args.match in c.name]
    modes = [tuple(f.split()) for f in args.flags or ("-O0", "-O2")]
    try:
        n, refused = check_operand_order(args.exe, tempfile.gettempdir(), chosen, modes, args.jobs)
        print(f"{n} cases behave as written out one at a time; {refused} refused by the compiler")
        return 0
    except RuntimeError as e:
        print(e)
        return 1


if __name__ == "__main__":
    sys.exit(main())
