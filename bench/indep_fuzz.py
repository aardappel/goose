#!/usr/bin/env python3
"""Differential fuzzing of the loops the compiler finds independent
(src/loopdep.h): random kernels whose loops store to and read from elements,
fields, rows and references at indices close to each other, over arrays of
their own, arrays handed to them (some calls passing one array twice, or
overlapping slices of it, or a view held in a field) and globals. Every program runs through the JIT as
it is and with `--reverse-independent`, which runs each such loop backwards: a
loop wrongly found independent gives another result. A third run without the
bounds-check pass, which infers nothing, is the reference for both. Programs
that differ are kept.

  python bench/indep_fuzz.py [--exe build/Release/goose.exe] [--seed 1] [--count 400]

With `--cc msvc` (or gcc, clang) each program is also built and run through
that compiler, which acts on what it is told; slower, so give a small count.
"""

import argparse
import os
import random
import re
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SIZE = 64


class Kernel:
    """One function: the arrays it can name, and a few loops over them."""

    def __init__(self, r, k):
        self.r, self.k = r, k
        self.n = 0
        self.params = []
        # (name, element kind), "int" and "byte" elements being scalars.
        self.arrays = [("gi", "i64"), ("gb", "u8")]
        for p in range(r.choice([1, 2, 2, 3])):
            kind = r.choice(["i64", "i64", "i64", "i32", "u8", "P"])
            if self.params and r.random() < 0.6:
                kind = self.params[0][1]
            form = r.choice(["[:]", "[:]", "[:]", f"[{SIZE}]&"])
            dist = r.choice(["", "", "", "distinct "])
            self.params.append((f"p{p}", kind, form, dist))
            self.arrays.append((f"p{p}", kind))
        self.locals = []
        for l in range(r.randint(0, 2)):
            kind = r.choice(["i64", "i32", "P"])
            self.locals.append((f"l{l}", kind))
            self.arrays.append((f"l{l}", kind))

    def index(self, iv):
        """An i64 index of at most SIZE - 1 for iv in 0..14."""
        r = self.r
        form = r.randint(0, 11)
        if form <= 3:
            return iv
        if form <= 6:
            return f"{iv} + {r.randint(1, 3)}"
        if form == 7:
            return f"{iv} * {r.choice([2, 3])} + {r.randint(0, 2)}"
        if form == 8:
            return f"{iv} + n + {r.randint(0, 1)}"
        if form == 9:
            return f"13 - {iv}"
        if form == 10:
            return r.choice(["n", "0", "5", "n + 2"])
        return f"({iv} & 3)"

    def place(self, iv):
        """A scalar place and its type."""
        r = self.r
        form = r.randint(0, 9)
        if form == 0:
            return f"grid[{self.index(iv)} & 7][{self.index(iv)} & 7]", "i64"
        if form == 1:
            return f"grid[{r.choice(['n', '3', iv + ' & 7'])}][{iv} & 7]", "i64"
        name, kind = r.choice(self.arrays)
        at = f"{name}[{self.index(iv)}]"
        if kind != "P":
            return at, kind
        return r.choice([(f"{at}.x", "i64"), (f"{at}.y", "i32"),
                         (f"{at}.v[{r.choice(['0', '1', iv + ' & 3'])}]", "i64")])

    def value(self, iv, scalars):
        r = self.r
        parts = []
        for _ in range(r.randint(1, 3)):
            if scalars and r.random() < 0.3:
                parts.append(r.choice(scalars))
            elif r.random() < 0.2:
                parts.append(r.choice([iv, "n", str(r.randint(0, 9))]))
            elif r.random() < 0.1:
                parts.append(f"bytes[{self.index(iv)}]")
            else:
                parts.append(self.place(iv)[0])
        return " + ".join(f"({p}) as i64 % 1000" if "[" in p else p for p in parts)

    def store(self, iv, scalars):
        p, t = self.place(iv)
        v = self.value(iv, scalars)
        op = self.r.choice(["=", "=", "="])
        if t != "i64":
            v = f"(({v}) & 127) as! {t}"
        return f"{p} {op} {v};"

    def loop(self):
        r = self.r
        self.n += 1
        iv = f"i{self.n}"
        lines, scalars = [], []
        head = f"for {iv} in {r.choice(['n + 6', '12', '2..12', 'n..12'])} {{"
        seq = r.random()
        if seq < 0.2:
            name, kind = r.choice([a for a in self.arrays if a[1] != "P"])
            head = f"for &e{self.n}, {iv} in {name}[{r.choice(['', '1', '2'])}..12] {{"
            lines.append(f"    e{self.n} = (({self.value(iv, [])}) & 127) as! {kind};")
        elif seq < 0.35:
            name, kind = r.choice([a for a in self.arrays if a[1] != "P"])
            head = f"for e{self.n}, {iv} in {name}[..12] {{"
            scalars.append(f"e{self.n}" if kind == "i64" else f"(e{self.n} as i64)")
        for s in range(r.randint(1, 3)):
            what = r.randint(0, 9)
            if what <= 1:
                scalars.append(f"t{self.n}{s}")
                lines.append(f"    let t{self.n}{s} = {self.value(iv, scalars[:-1])};")
            elif what == 2:
                # The next index can be 13 - k, or 3 * k + 2.
                k = r.choice([iv, f"{iv} + 1", f"13 - {iv}", f"{iv} & 7", "n + 2"])
                lines.append(f"    let k{self.n}{s} = {k};")
                p, t = self.place(f"k{self.n}{s}" if r.random() < 0.7 else iv)
                lines.append(f"    {p} = (({self.value(iv, scalars)}) & 127) as! {t};" if t != "i64"
                             else f"    {p} = {self.value(iv, scalars)};")
            elif what == 3 and any(k == "P" for _, k in self.arrays):
                name = r.choice([a for a, k in self.arrays if k == "P"])
                q = f"q{self.n}{s}"
                lines.append(f"    let {q} = &{name}[{self.index(iv)}];")
                lines.append(f"    {q}.{r.choice(['x', 'v[0]', 'v[' + iv + ' & 3]'])} = "
                             f"{self.value(iv, scalars)} + {q}.y;")
            elif what == 4:
                lines.append(f"    if {self.value(iv, scalars)} > {r.randint(0, 900)} {{ "
                             f"{self.store(iv, scalars)} }}")
            else:
                lines.append("    " + self.store(iv, scalars))
        if not any("] =" in l or "] +=" in l or re.search(r"\.[xy] =", l) or " = ((" in l
                   for l in lines):
            lines.append("    " + self.store(iv, scalars))
        return [head] + lines + ["}"]

    def shifted(self):
        """A loop between two parameters of one kind, some elements apart."""
        same = [(a[0], b[0], a[1]) for a in self.params for b in self.params
                if a[0] != b[0] and a[1] == b[1]]
        if not same:
            return self.loop()
        self.n += 1
        iv, (x, y, kind) = f"i{self.n}", self.r.choice(same)
        f = ".x" if kind == "P" else ""
        up, down = self.r.sample([0, 0, 1, 2], 2)
        return [f"for {iv} in 12 {{",
                f"    {x}[{iv} + {up}]{f} = {y}[{iv} + {down}]{f} ^ {self.r.randint(1, 7)};", "}"]

    def text(self):
        ps = "".join(f", {n}: {d}{k}{f}" for n, k, f, d in self.params)
        out = [f"fn kernel{self.k}(n: i64{ps}) {{"]
        out.append(f"    let bytes = bytes_of({self.r.choice(['gi', 'gb'])});")
        for name, kind in self.locals:
            fill = "P { 1, 2, [3; 4] }" if kind == "P" else "7"
            out.append(f"    var {name}: {kind}[{SIZE}] = [{fill}; {SIZE}];")
        for _ in range(self.r.randint(1, 3)):
            out += ["    " + l for l in (self.shifted() if self.r.random() < 0.3 else self.loop())]
        for name, kind in self.locals:
            out.append(f"    show{'P' if kind == 'P' else ''}({name}[..]);")
        return out + ["}"]

    def call(self):
        """A call; two parameters of one kind may get one array."""
        r = self.r
        args, used = [], set()
        for name, kind, form, dist in self.params:
            anydist = any(p[3] for p in self.params)
            pool = [f"{kind.lower()}a", f"{kind.lower()}b", f"{kind.lower()}c"]
            # gi has SIZE + 4 elements. A fixed-size reference needs exactly SIZE.
            if kind == "i64" and not anydist and "&" not in form:
                pool.append("gi")
            free = [p for p in pool if p not in used]
            a = r.choice(free if anydist or r.random() < 0.6 else pool)
            used.add(a)
            if "&" not in form:
                view = r.random()
                if not anydist and kind == "i64" and view < 0.3:
                    a = r.choice(["held.s", "view"])
                else:
                    a = f"{a}[{r.choice(['', '', '', '1', '2'])}..]"
            args.append(a)
        return f"kernel{self.k}(n{''.join(', ' + a for a in args)});"


def program(seed):
    r = random.Random(seed)
    kernels = [Kernel(r, k) for k in range(r.randint(1, 3))]
    lines = ["import std;", "struct P { x: i64, y: i32, v: i64[4] }", "struct Held { s: i64[:] }",
             f"var gi: i64[{SIZE + 4}] = [5; {SIZE + 4}];", f"var gb: u8[{SIZE + 4}] = [6; {SIZE + 4}];",
             "var grid: i64[8][8] = [[1; 8]; 8];",
             "fn show<T>(a: T[:]) { var h = 0; for x, i in a { h = (h * 31 + x as i64 * (i + 1)) % 1000003; } print(h); }",
             "fn showP(a: P[:]) {", "    var h = 0;",
             "    for &p, i in a { h = (h * 31 + p.x * (i + 1) + p.y * 7 + p.v[0] + p.v[1] * 3 + p.v[2] * 5 + p.v[3] * 7) % 1000003; }",
             "    print(h);", "}"]
    for k in kernels:
        lines += k.text()
    lines += ["fn main() {"]
    for kind in ("i64", "i32", "u8", "P"):
        for s in "abc":
            v = f"{kind.lower()}{s}"
            fill = "P { 1, 2, [3, 4, 5, 6] }" if kind == "P" else "0"
            lines.append(f"    var {v}: {kind}[{SIZE}] = [{fill}; {SIZE}];")
            m = r.randint(3, 40)
            if kind == "P":
                lines.append(f"    for i in {SIZE} {{ {v}[i].x = i * {m}; {v}[i].y = (i % {m}) as! i32; }}")
            else:
                lines.append(f"    for i in {SIZE} {{ {v}[i] = (i * {m} % 101) as! {kind}; }}")
    lines.append(f"    for i in {SIZE} {{ gi[i] = i * 3; gb[i] = (i * 5) as! u8; grid[i / 8][i % 8] = i; }}")
    lines.append("    let ns = [4, 5, 6];")
    lines += [f"    let held = Held {{ i64{r.choice('abc')}[..] }};",
              f"    var view = i64{r.choice('abc')}[..];",
              "    for n in ns {", f"        if n == 5 {{ view = i64{r.choice('abc')}[..]; }}"]
    for k in kernels:
        for _ in range(r.randint(1, 3)):
            lines.append("        " + k.call())
    lines.append("    }")
    for kind in ("i64", "i32", "u8"):
        lines += [f"    show({kind}{s}[..]);" for s in "abc"]
    lines += [f"    showP(p{s}[..]);" for s in "abc"]
    lines += ["    show(gi[..]);", "    show(gb[..]);", "    for i in 8 { show(grid[i][..]); }", "}"]
    return "\n".join(lines) + "\n"


def run(argv):
    try:
        p = subprocess.run(argv, capture_output=True, text=True, errors="replace", timeout=60)
    except subprocess.TimeoutExpired:
        return None
    return p.returncode, p.stdout, p.stderr


def check(args, out, seed):
    path = out / f"i{seed}.goose"
    path.write_text(program(seed), encoding="utf-8", newline="\n")
    level = ["-O0", "-O1", "-O2"][seed % 3]
    base = run([args.exe, level, "--jit", "--no-bce", str(path)])
    if base is None:
        return seed, f"TIMEOUT {path}", 0, 0
    if base[0]:
        error = next((l for l in base[2].splitlines() if ": error:" in l), "")
        if base[0] == 1 and error:
            return seed, "refused: " + error, 0, 0
        return seed, f"FAILED {path} without BCE (exit {base[0]}): {base[2]}", 0, 0
    lines = run([args.exe, level, "--check", "--bce-lines", str(path)])
    if lines is None or lines[0]:
        return seed, f"FAILED {path} with --bce-lines: {lines and lines[2]}", 0, 0
    loops = re.findall(r"^loop-line: .*?:\d+: (.*)$", lines[1] + lines[2], re.M)
    counts = sum(l == "independent" for l in loops), len(loops)
    runs = [("as it is", [args.exe, level, "--jit", str(path)]),
            ("reversed", [args.exe, level, "--jit", "--reverse-independent", str(path)])]
    if args.cc:
        exe = out / f"i{seed}.exe"
        built = run([args.exe, "build", level, "--cc", args.cc, "-o", str(exe), str(path)])
        if built is None or built[0]:
            return seed, f"the {args.cc} build failed: {built and built[2]}", *counts
        runs.append((args.cc, [str(exe)]))
    bad = [name for name, argv in runs if (run(argv) or (None, None))[:2] != base[:2]]
    if args.cc:
        exe.unlink()
    if bad:
        return seed, f"MISMATCH {path}: {', '.join(bad)}", *counts
    path.unlink()
    return seed, None, *counts


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", default=str(ROOT / "build" / "Release" / "goose.exe"))
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--count", type=int, default=400)
    ap.add_argument("--cc", help="also build with this C compiler and run that")
    ap.add_argument("-j", "--jobs", type=int, default=max(1, (os.cpu_count() or 2) // 2))
    ap.add_argument("--print", type=int, dest="show", help="print the program of this seed")
    args = ap.parse_args()
    if args.show is not None:
        print(program(args.show), end="")
        return 0
    args.exe = str(Path(args.exe).resolve())
    out = ROOT / "build" / "gen" / "indep_fuzz"
    out.mkdir(parents=True, exist_ok=True)
    ran = bad = refused = yes = loops = 0
    seeds = range(args.seed, args.seed + args.count)
    with ThreadPoolExecutor(args.jobs) as pool:
        for seed, why, y, n in pool.map(lambda s: check(args, out, s), seeds):
            yes, loops = yes + y, loops + n
            if why and why.startswith("refused"):
                refused += 1
                if refused <= 3:
                    print(f"seed {seed} {why}")
                continue
            ran += 1
            if why:
                bad += 1
                print(why)
    print(f"indep_fuzz: {ran} programs, {refused} refused; {yes} of {loops} loops independent, "
          f"{bad} mismatches")
    return 1 if bad or not ran else 0


if __name__ == "__main__":
    raise SystemExit(main())
